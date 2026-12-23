using System.Runtime.CompilerServices;
using Orbit.Bindings;
using static Orbit.Host.ActorProbe;

namespace Orbit.Host;

internal static class ComponentQueryProbe
{
    private const string Tag = "Orbit.Probe.Components";
    private sealed record Snapshot(AActor Owner, UActorComponent Script, UBoxComponent Box, UCameraComponent Camera);

    // Hold these proxies across reload and GC while their mesh is still part of this probe.
    private static readonly ConditionalWeakTable<USceneComponent, Snapshot> Snapshots = new();

    internal static void Verify(string evidence, AActor actor, USceneComponent mesh, USceneComponent? previous = null,
        bool alreadyExpired = false)
    {
        string path = Path.Combine(evidence, "component-queries.csv");
        var root = actor.GetRootComponent();
        var all = actor.GetComponents<UActorComponent>();
        var scenes = actor.GetComponents<USceneComponent>();
        var scriptType = TSubclassOf<UActorComponent>.Of<UOrbitScriptComponent>();
        var meshType = TSubclassOf<UActorComponent>.Of<UStaticMeshComponent>();
        if (root == null || root.GetName() != "DefaultSceneRoot" ||
            mesh is not UStaticMeshComponent || mesh.GetName() != "SignalMesh" ||
            actor.GetComponent<UOrbitScriptComponent>() is not UOrbitScanTargetScriptComponent script ||
            script.GetName() != "ManagedScript" || !script.IsValid() || !ReferenceEquals(script.GetOwner(), actor) ||
            actor.GetComponent<UBoxComponent>() is not { } box || actor.GetComponent<UCameraComponent>() is not { } camera ||
            !Same(all, root, mesh, script, box, camera) || !Same(scenes, root, mesh, box, camera) ||
            !Same(actor.GetComponents<UPrimitiveComponent>(), mesh, box) || !Same(actor.GetComponents<UMeshComponent>(), mesh) ||
            !ReferenceEquals(actor.GetComponent<UOrbitScanTargetScriptComponent>(), script) ||
            !ReferenceEquals(actor.GetComponentByClass(scriptType), script) ||
            !ReferenceEquals(actor.GetComponentByClass(meshType), mesh) ||
            !Same(actor.GetComponentsByClass(scriptType), script) ||
            !Same(actor.GetComponentsByClass(TSubclassOf<UActorComponent>.Of<UActorComponent>()), root, mesh, script, box, camera))
        {
            throw new InvalidOperationException($"Component query mismatch on {actor.Id.Key}, found {all.Length} components and {scenes.Length} scene components.");
        }

        ComponentLifetimeProbe.VerifyPair(actor, root, box, camera);
        bool switched = ReferenceEquals(previous, mesh);
        var tagged = actor.GetComponentsByTag<UActorComponent>(Tag);
        var scripts = actor.GetComponentsByTag(scriptType, Tag);
        var meshes = actor.GetComponentsByTag<UMeshComponent>(Tag);
        if (!ReferenceEquals(actor.FindComponentByTag<UOrbitScriptComponent>(Tag), switched ? script : null) ||
            !ReferenceEquals(actor.FindComponentByTag(meshType, Tag), switched ? mesh : null) ||
            (switched
                ? !Same(tagged, script, mesh) || !Same(scripts, script) || !Same(meshes, mesh)
                : tagged.Length != 0 || scripts.Length != 0 || meshes.Length != 0))
        {
            throw new InvalidOperationException($"Unexpected tag matches on {actor.Id.Key}, found {tagged.Length} components, {scripts.Length} scripts and {meshes.Length} meshes.");
        }

        string action;
        if (previous == null)
        {
            action = "bindings";
            VerifyArguments(actor);
            VerifyInterval(script);
            ComponentLifetimeProbe.VerifyRestrictions(actor, mesh, script);
            File.WriteAllText(path, "Event,Actor,Script,Mesh,All,Scenes,Tagged,TaggedScripts,TaggedMeshes,Box,Camera,TemporaryBox,TemporaryCamera\n");
        }
        else if (!Snapshots.TryGetValue(previous, out var prior))
        {
            throw new InvalidOperationException("The previous component query snapshot was lost.");
        }
        else if (switched)
        {
            action = "reused";
            if (!ReferenceEquals(prior.Owner, actor) || !ReferenceEquals(prior.Script, script) ||
                !ReferenceEquals(prior.Box, box) || !ReferenceEquals(prior.Camera, camera))
            {
                throw new InvalidOperationException("Hot reload replaced a script, box or camera proxy.");
            }
        }
        else
        {
            action = alreadyExpired ? "native-expired" : "expired";
            VerifyExpired(prior);
            ComponentLifetimeProbe.VerifyExpired(actor, prior.Box, prior.Camera);
            Snapshots.Remove(previous);
        }
        ulong? temporaryBox = null;
        ulong? temporaryCamera = null;
        if (!switched)
        {
            (temporaryBox, temporaryCamera) = ComponentLifetimeProbe.VerifyCreation(actor, root, box, camera);
            Snapshots.Add(mesh, new(actor, script, box, camera));
        }
        File.AppendAllText(path, FormattableString.Invariant(
            $"{action},{actor.Id.Key},{script.NativeKey},{mesh.NativeKey},{all.Length},{scenes.Length},{tagged.Length},{scripts.Length},{meshes.Length},{box.NativeKey},{camera.NativeKey},{temporaryBox},{temporaryCamera}\n"));
    }

    private static bool Same(UActorComponent[] actual, params UActorComponent[] expected)
    {
        return actual.Length == expected.Length && expected.All(item => actual.Contains(item, ReferenceEqualityComparer.Instance));
    }

    private static void VerifyArguments(AActor actor)
    {
        var childType = TSubclassOf<UActorComponent>.Of<UChildActorComponent>();
        if (actor.GetComponent<UChildActorComponent>() != null || actor.GetComponentsByClass(childType).Length != 0 ||
            actor.FindComponentByTag<UActorComponent>("Orbit.Probe.Missing") != null ||
            actor.GetComponentsByTag<UActorComponent>("Orbit.Probe.Missing").Length != 0)
        {
            throw new InvalidOperationException("A missing component or tag produced a match.");
        }
        Expect<ArgumentException>(() => actor.GetComponentByClass(default(TSubclassOf<UActorComponent>)));
        Expect<ArgumentException>(() => actor.GetComponentsByClass(default(TSubclassOf<UActorComponent>)));
        Expect<ArgumentException>(() => actor.FindComponentByTag<UActorComponent>(""));
        Expect<ArgumentException>(() => actor.GetComponentsByTag(childType, ""));
    }

    private static void VerifyInterval(UActorComponent script)
    {
        float original = script.GetComponentTickInterval();
        float interval = original == 0.125f ? 0.25f : 0.125f;
        try
        {
            script.SetComponentTickInterval(interval);
            if (script.GetComponentTickInterval() != interval)
            {
                throw new InvalidOperationException("The script did not accept a new component tick interval.");
            }
        }
        finally
        {
            script.SetComponentTickInterval(original);
        }
        if (script.GetComponentTickInterval() != original)
        {
            throw new InvalidOperationException("The script tick interval was not restored.");
        }
    }

    private static void VerifyExpired(Snapshot previous)
    {
        if (previous.Script.IsValid())
        {
            throw new InvalidOperationException("The destroyed actor's script is still valid.");
        }
        Expect<ObjectDisposedException>(() => previous.Script.GetName());
        Expect<ObjectDisposedException>(() => previous.Script.GetOwner());
        Expect<ObjectDisposedException>(() => previous.Script.GetComponentTickInterval());
        Expect<ObjectDisposedException>(() => previous.Owner.GetComponent<UOrbitScriptComponent>());
        Expect<ObjectDisposedException>(() => previous.Owner.GetComponents<UActorComponent>());
        Expect<ObjectDisposedException>(() => previous.Owner.AddComponent<UBoxComponent>());
    }
}
