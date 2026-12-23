namespace Orbit.Bindings;

public sealed unsafe partial class USceneComponent
{
    private readonly ActorWorld _world;
    private readonly ulong _key;

    internal USceneComponent(ActorWorld world, ulong key)
    {
        _world = world;
        _key = key;
    }

    public bool IsValid()
    {
        return _world.IsConnected && ReadBool(ActorWorld.ComponentIsValidSlot);
    }

    private static void Check(int result)
    {
        if (result == -1)
        {
            throw new ObjectDisposedException(nameof(USceneComponent), "The component or its owner is no longer valid.");
        }
        if (result != 0)
        {
            throw new InvalidOperationException($"UE rejected the component operation ({result}).");
        }
    }

    private FVector ReadVector(int slot)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, int>)_world.Function(slot);
        FVector value;
        Check(call(_key, &value));
        return value;
    }

    private void WriteVector(int slot, FVector value)
    {
        value.Validate();
        var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, int>)_world.Function(slot);
        Check(call(_key, &value));
    }

    private void Move(int slot, FVector position, bool teleport)
    {
        position.Validate();
        var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, byte, int>)_world.Function(slot);
        Check(call(_key, &position, teleport ? (byte)1 : (byte)0));
    }

    private void WriteVisibility(int slot, bool visible, bool propagateToChildren)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, byte, byte, int>)_world.Function(slot);
        Check(call(_key, visible ? (byte)1 : (byte)0, propagateToChildren ? (byte)1 : (byte)0));
    }

    private bool ReadBool(int slot)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, byte*, int>)_world.Function(slot);
        byte value;
        Check(call(_key, &value));
        return value != 0;
    }
}
