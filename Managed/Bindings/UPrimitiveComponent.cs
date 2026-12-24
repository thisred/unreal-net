namespace Orbit.Bindings;

[Flags]
public enum PhysicsAxes : byte
{
    None = 0, X = 1, Y = 2, Z = 4, All = X | Y | Z
}

public unsafe partial class UPrimitiveComponent : USceneComponent
{
    internal UPrimitiveComponent(ActorWorld world, ulong key) : base(world, key)
    {
    }

    /// <summary>Replace the unwelded body's six-degree-of-freedom locks. Pass None for both masks to unlock.</summary>
    public void SetPhysicsAxisLocks(PhysicsAxes translation, PhysicsAxes rotation)
    {
        if ((translation & ~PhysicsAxes.All) != 0) throw new ArgumentOutOfRangeException(nameof(translation));
        if ((rotation & ~PhysicsAxes.All) != 0) throw new ArgumentOutOfRangeException(nameof(rotation));
        var set = (delegate* unmanaged[Cdecl]<ulong, byte, byte, int>)_world.Function(ActorWorld.SetPhysicsAxisLocksSlot);
        int result = set(_key, (byte)translation, (byte)rotation);
        if (result == -3) throw new NotSupportedException("Expected a component with an unwelded physics body.");
        Check(result);
    }
}
