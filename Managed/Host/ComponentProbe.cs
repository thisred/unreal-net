using Orbit.Bindings;
using static Orbit.Host.ActorProbe;

namespace Orbit.Host;

internal static class ComponentProbe
{
    internal static void VerifyBindings(string evidence, ActorWorld world, AActor actor, USceneComponent mesh)
    {
        const string path = "/Game/Orbit/Blueprints/BP_ScanTarget.BP_ScanTarget_C";
        Expect<ArgumentException>(() => world.LoadActorClass("/Script/Engine.Actor"));
        Expect<ArgumentException>(() => world.LoadActorClass("/Game/Orbit/Blueprints/BP_ScanTarget.Wrong_C"));
        Expect<TypeLoadException>(() => world.LoadActorClass("/Game/Orbit/Blueprints/BP_Missing.BP_Missing_C"));
        var blueprint = world.LoadActorClass(path);
        var root = actor.GetRootComponent();
        if (actor.GetClassPath() != blueprint.Path || !ReferenceEquals(blueprint, world.LoadActorClass(path)) || root == null ||
            !ReferenceEquals(root, actor.GetRootComponent()) || ReferenceEquals(root, mesh) ||
            !ReferenceEquals(mesh, actor.FindSceneComponent("SignalMesh")) ||
            actor.FindSceneComponent("Missing") != null || actor.FindSceneComponent("signalmesh") != null)
        {
            throw new InvalidOperationException("Blueprint class or component lookup failed.");
        }
        Expect<ArgumentException>(() => actor.FindSceneComponent("Signal\0Mesh"));
        Expect<ArgumentOutOfRangeException>(() => mesh.SetRelativeLocation(new FVector(0, double.NaN, 0)));
        var origin = actor.GetActorLocation();
        if (root.GetComponentLocation() != origin || mesh.GetComponentLocation() != origin || mesh.IsVisible() ||
            root.GetNumChildrenComponents() < 1 || mesh.DoesSocketExist("OrbitMissingSocket") ||
            root.GetComponentRotation() != actor.GetActorRotation() || root.GetForwardVector() != actor.GetActorForwardVector() ||
            root.GetRightVector() != actor.GetActorRightVector() || root.GetUpVector() != actor.GetActorUpVector())
        {
            throw new InvalidOperationException("Unexpected Blueprint defaults after opening the panel.");
        }
        AutomaticBindingProbe.VerifyMesh(evidence, actor, root, mesh);
        ComponentQueryProbe.Verify(evidence, actor, mesh);
        mesh.SetVisibility(true);
        mesh.SetRelativeLocation(new FVector(2, -5, 0.25), teleport: true);
        var scale = new FVector(2, 0.5, 1.25);
        mesh.SetRelativeScale3D(scale);
        if (!mesh.IsVisible() || mesh.GetComponentScale() != scale || root.GetComponentLocation() != origin ||
            mesh.GetComponentLocation() != new FVector(origin.X + 2, origin.Y - 5, origin.Z + 0.25))
        {
            throw new InvalidOperationException("Scene component property round trip failed.");
        }
        mesh.SetRelativeLocation(default);
        mesh.SetRelativeScale3D(new FVector(1, 1, 1));
        mesh.SetVisibility(false);
        File.WriteAllText(Path.Combine(evidence, "components.txt"), "bindings\n");
    }

    internal static void VerifyTransition(string evidence, USceneComponent previous, AActor actor,
        USceneComponent current, bool switched, bool alreadyExpired)
    {
        if (alreadyExpired && !switched && ReferenceEquals(previous, current))
        {
            VerifyExpired(previous);
            return;
        }
        if (!current.IsValid() || !ReferenceEquals(actor.FindSceneComponent("SignalMesh"), current))
        {
            throw new InvalidOperationException("The active component no longer resolves to its original proxy.");
        }
        if (switched)
        {
            if (!ReferenceEquals(previous, current) || current is not UPrimitiveComponent primitive ||
                !ReferenceEquals(current.GetOwner(), actor) || !ReferenceEquals(current.GetAttachParent(), actor.GetRootComponent()) ||
                primitive.GetNumMaterials() < 1)
            {
                throw new InvalidOperationException("Hot reload replaced the mesh component.");
            }
            ComponentQueryProbe.Verify(evidence, actor, current, previous);
            File.AppendAllText(Path.Combine(evidence, "components.txt"), "reused\n");
        }
        else if (!ReferenceEquals(previous, current))
        {
            VerifyExpired(previous);
            ComponentQueryProbe.Verify(evidence, actor, current, previous, alreadyExpired);
            File.AppendAllText(Path.Combine(evidence, "components.txt"), alreadyExpired ? "native-expired\n" : "expired\n");
        }
    }

    private static void VerifyExpired(USceneComponent component)
    {
        if (component.IsValid())
        {
            throw new InvalidOperationException("A destroyed actor's component is still reachable.");
        }
        Expect<ObjectDisposedException>(() => component.GetComponentLocation());
        Expect<ObjectDisposedException>(() => ((UPrimitiveComponent)component).GetNumMaterials());
        Expect<ObjectDisposedException>(() => component.SetVisibility(false));
    }
}
