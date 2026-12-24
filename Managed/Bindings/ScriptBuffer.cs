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
    NestedElement = 16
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
            world.Function(ActorWorld.TransferScriptValueSlot);
        return transfer(owner, id, properties[name], (int)kind, data, count, write ? (byte)1 : (byte)0);
    }

    internal AActor? ResolveActor(ulong key)
    {
        return key == 0 ? null : world.FindActor(new ActorId(key));
    }

    internal ulong GetActorKey(AActor? value)
    {
        if (value != null && (value.Id.Key == 0 || !ReferenceEquals(value.World, world)))
        {
            throw new ArgumentException("Expected an actor in the same UE world.", nameof(value));
        }
        return value?.Id.Key ?? 0;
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
