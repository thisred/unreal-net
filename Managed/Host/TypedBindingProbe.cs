using Orbit.Bindings;
using Orbit.Contracts;
using static Orbit.Host.ActorProbe;

namespace Orbit.Host;

internal sealed class TypedBindingProbe
{
    private UMaterialInstanceDynamic? _lastDynamic;

    internal static void VerifyBindings(string evidence, ActorWorld world, ScanState state)
    {
        var actor = state.Target!;
        var mesh = state.SignalMesh!;
        var level = actor.GetLevel();
        const string asset = "/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial";
        Expect<ArgumentException>(() => world.LoadMaterial("/Engine/BasicShapes/Missing.Wrong"));
        var parent = world.LoadMaterial(asset);
        if (level == null || !level.IsValid() || !ReferenceEquals(level, actor.GetLevel()) ||
            !ReferenceEquals(parent, world.LoadMaterial(asset)) || parent.GetName() != "BasicShapeMaterial")
        {
            throw new InvalidOperationException("The level or shared material lost its proxy.");
        }
        var slots = mesh.GetMaterialSlotNames();
        if (slots.Length == 0 || !ReferenceEquals(mesh.GetMaterial(0), state.OriginalMaterial) ||
            mesh.GetMaterial(1000) != null || mesh.GetAllSocketNames().Length != 0)
        {
            throw new InvalidOperationException($"Unexpected slots or sockets on {mesh.GetNumMaterials()} materials.");
        }
        var root = actor.GetRootComponent()!;
        if (!root.GetChildrenComponents(true).Contains(mesh) || !mesh.GetParentComponents().Contains(root) ||
            mesh.GetChildrenComponents(false).Length != 0 || actor.GetAttachedActors().Length != 0 ||
            actor.GetOverlappingComponents().Length != 0 || mesh.GetOverlappingComponents().Length != 0)
        {
            throw new InvalidOperationException("Component array snapshot failed.");
        }
        VerifyActorArray(world, mesh);
        VerifyEnums(actor, mesh);
        mesh.SetCustomPrimitiveDataFloatArray(0, [0.125f, 0.5f, 1]);
        Expect<ArgumentOutOfRangeException>(() => mesh.SetCustomPrimitiveDataFloatArray(int.MaxValue, [1]));
        Expect<ArgumentOutOfRangeException>(() => mesh.SetCustomPrimitiveDataFloatArray(0, [float.NaN]));
        File.WriteAllLines(Path.Combine(evidence, "types.txt"),
            [$"level={level.GetName()}", $"slots={string.Join('|', slots)}", "actors=65", "enums=validated", "floats=validated"]);
        File.WriteAllText(Path.Combine(evidence, "materials.csv"), "Version,Percent,Name,Dynamic,R,G,B,A\n");
    }

    private static void VerifyActorArray(ActorWorld world, UPrimitiveComponent mesh)
    {
        var actors = new List<AActor>();
        try
        {
            // The first 64 keys fit in the stack buffer. The 65th forces the size negotiation path.
            for (int i = 0; i < 65; i++)
            {
                var actor = world.SpawnTargetPoint(new FVector(i, 0, 0));
                actors.Add(actor);
                mesh.IgnoreActorWhenMoving(actor, true);
            }
            var snapshot = mesh.CopyArrayOfMoveIgnoreActors();
            if (!snapshot.SequenceEqual(actors))
            {
                throw new InvalidOperationException($"Actor array identity or length mismatch: {snapshot.Length}.");
            }
        }
        finally
        {
            foreach (var actor in actors)
            {
                mesh.IgnoreActorWhenMoving(actor, false);
                actor.Destroy();
            }
        }
        if (mesh.CopyArrayOfMoveIgnoreActors().Length != 0)
        {
            throw new InvalidOperationException("Actor array did not clear.");
        }
    }

    private static void VerifyEnums(AActor actor, UPrimitiveComponent mesh)
    {
        if (actor.GetLocalRole() != ENetRole.ROLE_Authority || mesh.GetCollisionEnabled() != ECollisionEnabled.NoCollision ||
            mesh.GetSocketTransform("", ERelativeTransformSpace.RTS_World).Translation != mesh.GetComponentLocation())
        {
            throw new InvalidOperationException("UE enum readback failed.");
        }
        const ECollisionChannel channel = ECollisionChannel.ECC_Visibility;
        var original = mesh.GetCollisionResponseToChannel(channel);
        var changed = original == ECollisionResponse.ECR_Ignore ? ECollisionResponse.ECR_Block : ECollisionResponse.ECR_Ignore;
        mesh.SetCollisionResponseToChannel(channel, changed);
        Expect<ArgumentOutOfRangeException>(() => mesh.SetCollisionResponseToChannel(channel, (ECollisionResponse)256));
        Expect<ArgumentOutOfRangeException>(() => mesh.GetCollisionResponseToChannel((ECollisionChannel)(-1)));
        Expect<ArgumentOutOfRangeException>(() => actor.SetTickGroup((ETickingGroup)1));
        if (mesh.GetCollisionResponseToChannel(channel) != changed)
        {
            throw new InvalidOperationException("An invalid enum changed a collision response.");
        }
        mesh.SetCollisionResponseToChannel(channel, original);
        mesh.SetCollisionProfileName("NoCollision", updateOverlaps: true);
    }

    internal void VerifySwap(string evidence, ScanState state, UMaterialInterface? previousOriginal, int version)
    {
        var mesh = state.SignalMesh!;
        var material = mesh.GetMaterial(0);
        var color = default(FLinearColor);
        if (!ReferenceEquals(previousOriginal, state.OriginalMaterial))
        {
            throw new InvalidOperationException("The original material proxy changed during reload.");
        }
        if (version == 2)
        {
            if (material is not UMaterialInstanceDynamic active || !active.IsValid())
            {
                throw new InvalidOperationException("V2 did not install a dynamic material.");
            }
            if (_lastDynamic is { } expired)
            {
                if (expired.IsValid() || ReferenceEquals(expired, active))
                {
                    throw new InvalidOperationException("UE retained or reused the previous dynamic material.");
                }
                Expect<ObjectDisposedException>(() => expired.GetName());
                Expect<ObjectDisposedException>(() => expired.GetVectorParameterValue("Color"));
                Expect<ObjectDisposedException>(() => mesh.SetMaterial(0, expired));
                if (!ReferenceEquals(mesh.GetMaterial(0), active))
                {
                    throw new InvalidOperationException("A stale reference changed the active material.");
                }
                File.AppendAllText(Path.Combine(evidence, "material-gc.txt"), "expired\n");
            }
            _lastDynamic = active;
            color = active.GetVectorParameterValue("Color");
            Expect<ArgumentOutOfRangeException>(() => active.SetVectorParameterValue("Color", new FLinearColor(float.NaN, 0, 0)));
            if (color != new FLinearColor(0.5f, state.Percent / 100f, 1))
            {
                throw new InvalidOperationException($"Unexpected V2 color: {color}.");
            }
        }
        else if (!ReferenceEquals(material, previousOriginal))
        {
            throw new InvalidOperationException("V1 did not restore the original material.");
        }
        string row = FormattableString.Invariant(
            $"{version},{state.Percent},{material?.GetName()},{material is UMaterialInstanceDynamic},{color.R},{color.G},{color.B},{color.A}\n");
        File.AppendAllText(Path.Combine(evidence, "materials.csv"), row);
    }
}
