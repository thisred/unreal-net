namespace Orbit.Bindings;

// OrbitScriptBuffer.h uses element counts. Strings count UTF-16 code units and vectors count doubles.
internal enum ScriptValueKind
{
    String = 1,
    Vector = 2,
    IntArray = 3,
    Actor = 4,
    Enum = 5,
    Int32 = 6,
    Single = 7,
    Boolean = 8,
    Object = 9,
    Struct = 10,
    StructArray = 11,
    IntMap = 12,
    IntSet = 13,
    Container = 14,
    Element = 15,
    NestedElement = 16,
    Component = 17,
    // Math and gameplay tag bodies use the existing Struct packet.
    Rotator = 18,
    Transform = 19,
    LinearColor = 20,
    Name = 21,
    Text = 22,
    GameplayTag = 23,
    Class = 24,
    SoftObject = 25,
    SoftClass = 26,
    Weak = 27,
    Interface = 28,
    NativeComponent = 31,
    NativeEnum = 32,
    Double = 33,
    Int64 = 34,
    Byte = 35,
    DynamicDelegate = 36,
    GameplayTagContainer = 38,
    PrimaryAssetType = 39,
    PrimaryAssetId = 40
}

internal sealed unsafe partial class ScriptAccess
{
    internal int Transfer(string name, ScriptValueKind kind, void* data, int count, bool write)
    {
        ObjectDisposedException.ThrowIf(!IsCurrent, typeof(UObject));
        if (write)
        {
            CheckEnabled();
        }
        var transfer = (delegate* unmanaged[Cdecl]<ulong, uint, int, int, void*, int, byte, int>)
            world.Function(ActorWorld.TransferScriptValueSlot, recoverySafe: !write);
        return transfer(owner, id, properties[name], (int)kind, data, count, write ? (byte)1 : (byte)0);
    }

    internal AActor? ResolveActor(ulong key)
    {
        ValidateActorWorld(key);
        return key == 0 ? null : world.FindActor(new ActorId(key));
    }

    // An external Blueprint can build the call frame before a mount is selected.
    // Never let a foreign actor masquerade as a null parameter in that case.
    private void ValidateActorWorld(ulong key)
    {
        if (key != 0 && key >> 32 != world.BindingMount)
            throw new ArgumentException("The actor parameter belongs to another UE world.");
    }

    // Only strong references resolve the versioned script. All replacements are attached
    // before OnReload starts, but public GetScript<T>() stays gated until recovery succeeds.
    internal T? ResolveActor<T>(ulong key) where T : AActor
    {
        ValidateActorWorld(key);
        return key != 0 && world.IsValid(new ActorId(key)) &&
            world.ActorScripts?.GetValueOrDefault(key) is T { Access.IsCurrent: true } script ? script : null;
    }

    internal ulong GetActorKey(AActor? value)
    {
        if (value == null) return 0;
        if (value.Id.Key == 0 || !ReferenceEquals(value.World, world))
        {
            throw new ArgumentException("Expected an actor in the same UE world.", nameof(value));
        }
        // Stable native proxies never attach a behavior. A retired script can still carry
        // the same world and id as its replacement, including when upcast to AActor.
        if (value.NativeActor != null)
            ObjectDisposedException.ThrowIf(!ReferenceEquals(ResolveActor<AActor>(value.Id.Key), value), value);
        return value.Id.Key;
    }

    // References can cross owners. Resolve by the tracked component key, never by
    // the owner's class or the native script id. Candidate scripts are readable in OnReload.
    internal T? ResolveComponent<T>(ulong key) where T : UActorComponent
    {
        return key != 0 && world.IsComponentValid(key) &&
            world.ComponentScripts?.Find(key) is T { Access.IsCurrent: true } script ? script : null;
    }

    internal ulong GetComponentKey(UActorComponent? value)
    {
        if (value == null) return 0;
        if (value.NativeKey == 0 || value.NativeActor == null)
            throw new ArgumentException("Expected a bound component script.", nameof(value));
        ulong key = value.GetNativeKey(world);
        ObjectDisposedException.ThrowIf(!ReferenceEquals(ResolveComponent<UActorComponent>(key), value), value);
        return key;
    }

    internal UObject? ResolveObject(ulong key)
    {
        return world.GetObjectProxy<UObject>(key);
    }

    internal ulong GetObjectKey(UObject? value)
    {
        return value?.GetNativeKey(world) ?? 0;
    }
}

public abstract partial class ActorBehavior
{
    /// <summary>Maximum UTF-16 code units or array elements per live property.</summary>
    public const int MaxPropertyElements = 65536;

    protected double ReadDouble(string name) => new ScriptValue(Native, name).ReadDouble();
    protected void WriteDouble(string name, double value) => new ScriptValue(Native, name).WriteDouble(value);

    protected string ReadString(string name)
    {
        return new ScriptValue(Native, name).ReadString();
    }

    protected void WriteString(string name, string value)
    {
        new ScriptValue(Native, name).WriteString(value);
    }

    protected int[] ReadIntArray(string name)
    {
        return new ScriptValue(Native, name).ReadIntArray();
    }

    protected void WriteIntArray(string name, int[] value)
    {
        new ScriptValue(Native, name).WriteIntArray(value);
    }

    protected FVector ReadLiveVector(string name)
    {
        return new ScriptValue(Native, name).ReadLiveVector();
    }

    protected void WriteLiveVector(string name, FVector value)
    {
        new ScriptValue(Native, name).WriteLiveVector(value);
    }

    protected AActor? ReadActorReference(string name)
    {
        return new ScriptValue(Native, name).ReadActorReference();
    }

    protected void WriteActorReference(string name, AActor? value)
    {
        new ScriptValue(Native, name).WriteActorReference(value);
    }

    protected T? ReadActorReference<T>(string name) where T : AActor
    {
        return new ScriptValue(Native, name).ReadActorReference<T>();
    }

    protected void WriteActorReference<T>(string name, T? value) where T : AActor
    {
        new ScriptValue(Native, name).WriteActorReference<T>(value);
    }

    protected T? ReadComponentReference<T>(string name) where T : UActorComponent
    {
        return new ScriptValue(Native, name).ReadComponentReference<T>();
    }

    protected void WriteComponentReference<T>(string name, T? value) where T : UActorComponent
    {
        new ScriptValue(Native, name).WriteComponentReference<T>(value);
    }

    protected UObject? ReadObjectReference(string name)
    {
        return new ScriptValue(Native, name).ReadObjectReference();
    }

    protected void WriteObjectReference(string name, UObject? value)
    {
        new ScriptValue(Native, name).WriteObjectReference(value);
    }

    protected T ReadStruct<T, TCodec>(string name) where T : struct where TCodec : IScriptStructCodec<T>
    {
        return new ScriptValue(Native, name).ReadStruct<T, TCodec>();
    }

    protected void WriteStruct<T, TCodec>(string name, T value) where T : struct where TCodec : IScriptStructCodec<T>
    {
        new ScriptValue(Native, name).WriteStruct<T, TCodec>(value);
    }

    protected T[] ReadStructArray<T, TCodec>(string name) where T : struct where TCodec : IScriptStructCodec<T>
    {
        return new ScriptValue(Native, name).ReadStructArray<T, TCodec>();
    }

    protected void WriteStructArray<T, TCodec>(string name, T[] value) where T : struct where TCodec : IScriptStructCodec<T>
    {
        new ScriptValue(Native, name).WriteStructArray<T, TCodec>(value);
    }

    protected ScriptStructReader ReadScriptStruct(string name)
    {
        return new ScriptStructReader(new ScriptValue(Native, name).ReadStruct(), Native);
    }

    protected void WriteScriptStruct(string name, ScriptStructWriter writer)
    {
        new ScriptValue(Native, name).WriteStruct(writer.Bytes);
    }

    protected byte ReadEnumByte(string name)
    {
        return new ScriptValue(Native, name).ReadEnumByte();
    }

    protected void WriteEnumByte(string name, byte value)
    {
        new ScriptValue(Native, name).WriteEnumByte(value);
    }
}
