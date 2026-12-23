namespace Orbit.Bindings;

/// <summary>A borrowed UE object. Keeping this proxy alive does not prevent native garbage collection.</summary>
public abstract unsafe partial class UObject
{
    private protected readonly ActorWorld _world;
    private protected readonly ulong _key;

    internal UObject(ActorWorld world, ulong key)
    {
        _world = world;
        _key = key;
    }

    internal static UObject CreateProxy(ActorWorld world, ulong key)
    {
        return world.ReadValue<byte>(ActorWorld.ObjectKindSlot, key) switch
        {
            1 => new ULevel(world, key),
            2 => new UMaterialInterface(world, key),
            3 => new UMaterialInstanceDynamic(world, key),
            4 => new UPhysicalMaterial(world, key),
            0 => throw new ObjectDisposedException(nameof(UObject)),
            _ => throw new NotSupportedException("UE returned an unsupported object type.")
        };
    }

    internal ulong GetNativeKey(ActorWorld world)
    {
        if (!ReferenceEquals(_world, world))
        {
            throw new ArgumentException("The object belongs to a different world.", nameof(world));
        }
        return _key;
    }

    public bool IsValid()
    {
        return _world.IsConnected && _world.ReadValue<byte>(ActorWorld.ObjectKindSlot, _key) != 0;
    }

    public string GetName()
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, char*, int, int>)_world.Function(ActorWorld.GetObjectNameSlot);
        const int capacity = 1040;
        char* text = stackalloc char[capacity];
        int length = call(_key, text, capacity);
        if (length < 0)
        {
            Check(length);
        }
        if (length > capacity)
        {
            throw new InvalidOperationException("UE returned a name longer than the supported object name.");
        }
        return new string(text, 0, length);
    }

    private protected static void Check(int result)
    {
        if (result == -1)
        {
            throw new ObjectDisposedException(nameof(UObject), "The UE object or an argument is no longer valid.");
        }
        if (result != 0)
        {
            throw new InvalidOperationException($"UE rejected the object operation ({result}).");
        }
    }
}

public sealed partial class ULevel : UObject
{
    internal ULevel(ActorWorld world, ulong key) : base(world, key)
    {
    }
}

public partial class UMaterialInterface : UObject
{
    internal UMaterialInterface(ActorWorld world, ulong key) : base(world, key)
    {
    }
}

public sealed partial class UMaterialInstanceDynamic : UMaterialInterface
{
    internal UMaterialInstanceDynamic(ActorWorld world, ulong key) : base(world, key)
    {
    }
}

public sealed partial class UPhysicalMaterial : UObject
{
    internal UPhysicalMaterial(ActorWorld world, ulong key) : base(world, key)
    {
    }
}
