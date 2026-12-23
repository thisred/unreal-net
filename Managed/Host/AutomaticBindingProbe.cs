using Orbit.Bindings;
using static Orbit.Host.ActorProbe;

namespace Orbit.Host;

internal static class AutomaticBindingProbe
{
    internal static void VerifyActor(string evidence, AActor actor)
    {
        var original = actor.GetTransform();
        Expect<ArgumentOutOfRangeException>(() => actor.SetActorTransform(default));
        var pose = new FTransform(new FVector(1048576.0625, -3, 40), new FQuat(0, 0, 0.6, 0.8), new FVector(1.5, 2, 3));
        if (!actor.SetActorTransform(pose, teleport: true))
        {
            throw new InvalidOperationException("UE rejected the target transform.");
        }
        var read = actor.GetTransform();
        if (read.Translation != pose.Translation || read.Scale3D != pose.Scale3D ||
            Math.Abs(read.Rotation.Z - 0.6) > 1e-6 || Math.Abs(read.Rotation.W - 0.8) > 1e-6)
        {
            throw new InvalidOperationException($"Transform round trip failed: {read}");
        }
        actor.AddActorWorldOffset(new FVector(1, 2, -3), teleport: true);
        if (actor.GetActorLocation() != new FVector(1048577.0625, -1, 37) ||
            !actor.SetActorLocationAndRotation(original.Translation, new FRotator(0, 45, 0), teleport: true))
        {
            throw new InvalidOperationException("Combined translation and rotation failed.");
        }
        actor.GetActorEyesViewPoint(out var location, out var rotation);
        if (location != original.Translation || Math.Abs(rotation.Yaw - 45) > 1e-6 ||
            !actor.SetActorTransform(original, teleport: true))
        {
            throw new InvalidOperationException($"Unexpected viewpoint: {location} {rotation}");
        }
        File.WriteAllText(Path.Combine(evidence, "automatic.txt"), "transform\nviewpoint\n");
    }

    internal static void VerifyMesh(string evidence, AActor actor, USceneComponent root, USceneComponent mesh)
    {
        if (mesh is not UPrimitiveComponent primitive || root is UPrimitiveComponent ||
            root.GetAttachParent() != null || !ReferenceEquals(mesh.GetAttachParent(), root) ||
            !ReferenceEquals(mesh.GetOwner(), actor) ||
            !Enumerable.Range(0, root.GetNumChildrenComponents()).Any(i => ReferenceEquals(root.GetChildComponent(i), mesh)))
        {
            throw new InvalidOperationException("The Blueprint hierarchy lost proxy identity.");
        }
        var original = mesh.GetRelativeTransform();
        mesh.SetRelativeLocationAndRotation(new FVector(2, 3, 4), new FRotator(0, 30, 0), teleport: true);
        var world = mesh.GetComponentToWorld();
        actor.GetActorBounds(false, out var origin, out var extent);
        // The cooked mesh's local bounding box is slightly offset from its pivot.
        const double tolerance = 1e-4;
        if (mesh.GetRelativeTransform().Translation != new FVector(2, 3, 4) ||
            world.Translation != mesh.GetSocketLocation("") ||
            !(Math.Abs(world.Translation.X - origin.X) < tolerance && Math.Abs(world.Translation.Y - origin.Y) < tolerance &&
              Math.Abs(world.Translation.Z - origin.Z) < tolerance) ||
            !(extent.X > 0 && extent.Y > 0 && extent.Z > 0))
        {
            throw new InvalidOperationException($"Unexpected mesh bounds: {world} {origin} {extent}");
        }
        mesh.SetRelativeTransform(original, teleport: true);
        var interval = mesh.GetComponentTickInterval();
        mesh.SetComponentTickInterval(0.125f);
        if (mesh.GetComponentTickInterval() != 0.125f || primitive.GetNumMaterials() < 1 ||
            primitive.GetCollisionProfileName() != "NoCollision" || primitive.IsCollisionEnabled() ||
            primitive.GetGenerateOverlapEvents() || primitive.IsOverlappingComponent(primitive))
        {
            throw new InvalidOperationException("Unexpected mesh tick, material or collision settings.");
        }
        mesh.SetComponentTickInterval(interval);
        primitive.SetGenerateOverlapEvents(true);
        if (!primitive.GetGenerateOverlapEvents())
        {
            throw new InvalidOperationException("Overlap events were not enabled.");
        }
        primitive.SetGenerateOverlapEvents(false);
        File.AppendAllText(Path.Combine(evidence, "automatic.txt"), "hierarchy\nprimitive\n");
    }
}
