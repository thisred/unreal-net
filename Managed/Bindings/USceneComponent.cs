namespace Orbit.Bindings;

public unsafe partial class USceneComponent
{
    private protected readonly ActorWorld _world;
    private protected readonly ulong _key;

    internal ulong NativeKey
    {
        get { return _key; }
    }

    internal USceneComponent(ActorWorld world, ulong key)
    {
        _world = world;
        _key = key;
    }

    internal static USceneComponent CreateProxy(ActorWorld world, ulong key)
    {
        var query = (delegate* unmanaged[Cdecl]<ulong, byte*, int>)world.Function(ActorWorld.ComponentIsPrimitiveSlot);
        byte primitive;
        Check(query(key, &primitive));
        return primitive != 0 ? new UPrimitiveComponent(world, key) : new USceneComponent(world, key);
    }

    public bool IsValid()
    {
        return _world.IsConnected && ReadBool(ActorWorld.ComponentIsValidSlot);
    }

    private protected static void Check(int result)
    {
        if (result == -1)
        {
            throw new ObjectDisposedException(nameof(USceneComponent), "The component or its owner is no longer valid.");
        }
        if (result == -3)
        {
            throw new NotSupportedException("The component's owner is not registered in this world.");
        }
        if (result != 0)
        {
            throw new InvalidOperationException($"UE rejected the component operation ({result}).");
        }
    }

    private protected FVector ReadVector(int slot)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, int>)_world.Function(slot);
        FVector value;
        Check(call(_key, &value));
        return value;
    }

    private protected void WriteVector(int slot, FVector value)
    {
        value.Validate();
        var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, int>)_world.Function(slot);
        Check(call(_key, &value));
    }

    private protected void Move(int slot, FVector position, bool teleport)
    {
        position.Validate();
        var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, byte, int>)_world.Function(slot);
        Check(call(_key, &position, teleport ? (byte)1 : (byte)0));
    }

    private protected void WriteVisibility(int slot, bool visible, bool propagateToChildren)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, byte, byte, int>)_world.Function(slot);
        Check(call(_key, visible ? (byte)1 : (byte)0, propagateToChildren ? (byte)1 : (byte)0));
    }

    private protected bool ReadBool(int slot)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, byte*, int>)_world.Function(slot);
        byte value;
        Check(call(_key, &value));
        return value != 0;
    }
}
