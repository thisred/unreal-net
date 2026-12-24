namespace Orbit.Bindings;

internal enum NativeObjectKind : byte
{
    Invalid = 0,
    Level = 1,
    MaterialInterface = 2,
    MaterialInstanceDynamic = 3,
    PhysicalMaterial = 4,
    StaticMesh = 5,
    Texture = 6,
    Texture2D = 7,
    Material = 8,
    Object = 9,
    SoundBase = 10,
    DataAsset = 11,
    PrimaryDataAsset = 12,
    DataTable = 13,
    ManagedObject = 14
}

/// <summary>A borrowed UE object. Keeping this proxy alive does not prevent native garbage collection.</summary>
public abstract unsafe partial class UObject
{
    private sealed class ObjectProxy(ActorWorld world, ulong key) : UObject(world, key);

    private ActorWorld? _owner;
    private protected ulong _key { get; private set; }
    private protected ActorWorld _world
    {
        get
        {
            if (_owner == null) throw new InvalidOperationException("Create a managed UObject with World.NewObject<T>().");
            ObjectDisposedException.ThrowIf(!IsCurrent, this);
            return _owner;
        }
    }

    protected UObject() { }

    internal UObject(ActorWorld world, ulong key)
    {
        _owner = world;
        _key = key;
    }

    internal static UObject CreateProxy(ActorWorld world, ulong key)
    {
        return world.ReadValue<NativeObjectKind>(ActorWorld.ObjectKindSlot, key) switch
        {
            NativeObjectKind.Level => new ULevel(world, key),
            NativeObjectKind.MaterialInterface => new UMaterialInterface(world, key),
            NativeObjectKind.MaterialInstanceDynamic => new UMaterialInstanceDynamic(world, key),
            NativeObjectKind.PhysicalMaterial => new UPhysicalMaterial(world, key),
            NativeObjectKind.StaticMesh => new UStaticMesh(world, key),
            NativeObjectKind.Texture => new UTexture(world, key),
            NativeObjectKind.Texture2D => new UTexture2D(world, key),
            NativeObjectKind.Material => new UMaterial(world, key),
            NativeObjectKind.SoundBase => new USoundBase(world, key),
            NativeObjectKind.DataAsset => new UDataAsset(world, key),
            NativeObjectKind.PrimaryDataAsset => new UPrimaryDataAsset(world, key),
            NativeObjectKind.DataTable => new UDataTable(world, key),
            NativeObjectKind.ManagedObject => world.BindObject(key, ReadName(world, key, ActorWorld.ReadManagedObjectTypeSlot)),
            NativeObjectKind.Object => new ObjectProxy(world, key),
            NativeObjectKind.Invalid => throw new ObjectDisposedException(nameof(UObject)),
            _ => throw new NotSupportedException("UE returned an unsupported object type.")
        };
    }

    internal static NativeObjectKind AssetKind<T>() where T : UObject
    {
        if (typeof(T) == typeof(UObject)) return NativeObjectKind.Object;
        if (typeof(T).IsAssignableTo(typeof(UPrimaryDataAsset))) return NativeObjectKind.PrimaryDataAsset;
        if (typeof(T).IsAssignableTo(typeof(UDataAsset))) return NativeObjectKind.DataAsset;
        if (typeof(T) == typeof(UDataTable)) return NativeObjectKind.DataTable;
        if (typeof(T) == typeof(UPhysicalMaterial)) return NativeObjectKind.PhysicalMaterial;
        if (typeof(T) == typeof(UStaticMesh)) return NativeObjectKind.StaticMesh;
        if (typeof(T) == typeof(UTexture)) return NativeObjectKind.Texture;
        if (typeof(T) == typeof(UTexture2D)) return NativeObjectKind.Texture2D;
        if (typeof(T) == typeof(UMaterialInterface)) return NativeObjectKind.MaterialInterface;
        if (typeof(T) == typeof(UMaterial)) return NativeObjectKind.Material;
        if (typeof(T) == typeof(USoundBase)) return NativeObjectKind.SoundBase;
        throw new NotSupportedException($"Asset loading is not supported for {typeof(T).Name}.");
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
        return IsCurrent && _owner is { IsConnected: true } world &&
            world.ReadValue<NativeObjectKind>(ActorWorld.ObjectKindSlot, _key) != NativeObjectKind.Invalid;
    }

    public string GetName() => ReadName(ActorWorld.GetObjectNameSlot);

    /// <summary>The actual UE class, including for assets without a specialized managed proxy.</summary>
    public string GetClassPath() => ReadName(ActorWorld.GetObjectClassPathSlot);

    /// <summary>Full object path, including the owning package.</summary>
    public string GetPathName() => ReadName(ActorWorld.GetObjectPathSlot);

    private string ReadName(int slot) => ReadName(_world, _key, slot);

    private static string ReadName(ActorWorld world, ulong key, int slot)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, char*, int, int>)world.Function(slot);
        const int capacity = 1040;
        char* text = stackalloc char[capacity];
        int length = call(key, text, capacity);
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

[NativeObjectBase("Engine/DataAsset.h")]
public partial class UDataAsset : UObject
{
    protected UDataAsset() { }
    internal UDataAsset(ActorWorld world, ulong key) : base(world, key) { }
}

[NativeObjectBase("Engine/DataAsset.h")]
public partial class UPrimaryDataAsset : UDataAsset
{
    protected UPrimaryDataAsset() { }
    internal UPrimaryDataAsset(ActorWorld world, ulong key) : base(world, key) { }
}

public sealed partial class UDataTable : UObject
{
    internal UDataTable(ActorWorld world, ulong key) : base(world, key) { }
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

public sealed partial class UMaterial : UMaterialInterface
{
    internal UMaterial(ActorWorld world, ulong key) : base(world, key)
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

public sealed partial class UStaticMesh : UObject
{
    internal UStaticMesh(ActorWorld world, ulong key) : base(world, key)
    {
    }
}

/// <summary>A borrowed sound asset, including UE Sound Waves and Sound Cues.</summary>
public sealed partial class USoundBase : UObject
{
    internal USoundBase(ActorWorld world, ulong key) : base(world, key)
    {
    }
}

public partial class UTexture : UObject
{
    internal UTexture(ActorWorld world, ulong key) : base(world, key)
    {
    }
}

public sealed partial class UTexture2D : UTexture
{
    internal UTexture2D(ActorWorld world, ulong key) : base(world, key)
    {
    }
}
