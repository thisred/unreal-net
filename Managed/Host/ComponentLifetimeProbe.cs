using Orbit.Bindings;
using static Orbit.Host.ActorProbe;

namespace Orbit.Host;

internal static class ComponentLifetimeProbe
{
    internal static void VerifyNativeActor(string evidence, ActorWorld world, AActor actor, AActor other)
    {
        var root = actor.GetRootComponent();
        var original = actor.GetComponents<UActorComponent>();
        var pivot = actor.AddComponent<USceneComponent>();
        var mesh = actor.AddComponent<UStaticMeshComponent>();
        AssetProbe.VerifyNativeMesh(evidence, world, mesh);
        var child = actor.AddComponent<UChildActorComponent>();
        var box = actor.AddComponent<UBoxComponent>();
        var camera = actor.AddComponent<UCameraComponent>();
        USceneComponent[] added = [pivot, mesh, child, box, camera];
        if (root == null || actor.GetComponents<UActorComponent>().Length != original.Length + added.Length ||
            actor.FindComponent<UActorComponent>(default) != null || actor.FindComponent<UBoxComponent>(camera.Id) != null)
        {
            throw new InvalidOperationException("Unexpected dynamic components on the native target point.");
        }
        foreach (var component in added)
        {
            if (!component.IsValid() || !ReferenceEquals(component.GetAttachParent(), root) ||
                !ReferenceEquals(actor.FindComponent<USceneComponent>(component.Id), component) ||
                other.FindComponent<UActorComponent>(component.Id) != null)
            {
                throw new InvalidOperationException($"Component identity escaped its owning actor: {component.GetName()}.");
            }
        }
        pivot.SetRelativeLocation(new FVector(10, 20, 30));
        if (!mesh.AttachTo(pivot) || !child.AttachTo(pivot) || !box.AttachTo(pivot) || !camera.AttachTo(box) ||
            camera.GetComponentLocation() != pivot.GetComponentLocation())
        {
            throw new InvalidOperationException("Dynamic descendants did not follow the new parent transform.");
        }
        var names = new List<string>();
        foreach (var component in added.Reverse())
        {
            names.Add(component.GetType().Name);
            component.DestroyComponent();
            if (component.IsValid() || actor.FindComponent<USceneComponent>(component.Id) != null)
            {
                throw new InvalidOperationException("A removed component is still reachable on the target point.");
            }
        }
        var remaining = actor.GetComponents<UActorComponent>();
        if (remaining.Length != original.Length || !original.All(remaining.Contains))
        {
            throw new InvalidOperationException("Dynamic component cleanup changed the native actor's original components.");
        }
        File.WriteAllLines(Path.Combine(evidence, "native-components.txt"), names);
    }

    internal static void VerifyPair(AActor actor, USceneComponent root, UBoxComponent box, UCameraComponent camera)
    {
        if (!ReferenceEquals(box.GetOwner(), actor) || !ReferenceEquals(camera.GetOwner(), actor) ||
            !ReferenceEquals(box.GetAttachParent(), root) || !ReferenceEquals(camera.GetAttachParent(), box) ||
            !ReferenceEquals(actor.FindComponent<UActorComponent>(box.Id), box) ||
            !ReferenceEquals(actor.FindComponent<UCameraComponent>(camera.Id), camera))
        {
            throw new InvalidOperationException("Unexpected owner, parent or identity for a runtime component.");
        }
    }

    internal static void VerifyRestrictions(AActor actor, USceneComponent mesh, UActorComponent script)
    {
        Expect<ArgumentException>(() => actor.AddComponent(default(TSubclassOf<UActorComponent>)));
        Expect<NotSupportedException>(() => actor.AddComponent<UActorComponent>());
        Expect<NotSupportedException>(() => actor.AddComponent<UOrbitScanTargetScriptComponent>());
        Expect<NotSupportedException>(mesh.DestroyComponent);
        Expect<NotSupportedException>(script.DestroyComponent);
        if (!mesh.IsValid() || !script.IsValid() || actor.GetComponents<UActorComponent>().Length != 5)
        {
            throw new InvalidOperationException("Rejected edits changed the Blueprint's components.");
        }
    }

    internal static (ulong Box, ulong Camera) VerifyCreation(AActor actor, USceneComponent root,
        UBoxComponent retainedBox, UCameraComponent retainedCamera)
    {
        var box = (UBoxComponent)actor.AddComponent(TSubclassOf<UActorComponent>.Of<UBoxComponent>());
        var camera = actor.AddComponent<UCameraComponent>();
        if (actor.GetComponents<UBoxComponent>().Length != 2 || actor.GetComponents<UCameraComponent>().Length != 2 ||
            !ReferenceEquals(camera.GetAttachParent(), root) || box.IsCollisionEnabled() || box.GetGenerateOverlapEvents() ||
            camera.IsActive() || !camera.AttachTo(box))
        {
            throw new InvalidOperationException("Unexpected registration, defaults or attachment of temporary components.");
        }
        VerifyPair(actor, root, box, camera);
        var extent = new FVector(8, 12, 16);
        box.SetBoxExtent(extent);
        Expect<ArgumentOutOfRangeException>(() => box.SetBoxExtent(new FVector(1, -1, 0)));
        Expect<ArgumentOutOfRangeException>(() => box.SetBoxExtent(new FVector(double.NaN, 1, 1)));
        if (box.GetUnscaledBoxExtent() != extent || box.GetScaledBoxExtent() != extent)
        {
            throw new InvalidOperationException("The temporary box failed its extent round trip.");
        }
        Expect<InvalidOperationException>(box.DestroyComponent);
        VerifyPair(actor, root, box, camera);
        camera.DestroyComponent();
        if (box.GetNumChildrenComponents() != 0)
        {
            throw new InvalidOperationException("A destroyed child remains attached to the temporary box.");
        }
        box.DestroyComponent();
        VerifyExpired(actor, box, camera);
        if (actor.GetComponents<UActorComponent>().Length != 5 ||
            !ReferenceEquals(actor.GetComponent<UBoxComponent>(), retainedBox) ||
            !ReferenceEquals(actor.GetComponent<UCameraComponent>(), retainedCamera))
        {
            throw new InvalidOperationException("Deleting temporary components changed the retained pair.");
        }
        return (box.NativeKey, camera.NativeKey);
    }

    internal static void VerifyExpired(AActor actor, UBoxComponent box, UCameraComponent camera)
    {
        if (box.IsValid() || camera.IsValid() || actor.FindComponent<UBoxComponent>(box.Id) != null ||
            actor.FindComponent<UCameraComponent>(camera.Id) != null)
        {
            throw new InvalidOperationException("A deleted runtime component is still reachable.");
        }
        Expect<ObjectDisposedException>(box.DestroyComponent);
        Expect<ObjectDisposedException>(camera.DestroyComponent);
        Expect<ObjectDisposedException>(() => box.GetUnscaledBoxExtent());
        Expect<ObjectDisposedException>(() => camera.SetFieldOfView(80));
    }
}
