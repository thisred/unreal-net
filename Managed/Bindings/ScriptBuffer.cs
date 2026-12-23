namespace Orbit.Bindings;

// OrbitScriptBuffer.h uses element counts. Strings count UTF-16 code units and vectors count doubles.
internal enum ScriptValueKind
{
    String = 1,
    Vector = 2,
    IntArray = 3,
    Actor = 4,
    Enum = 5
}

internal sealed unsafe partial class ScriptAccess
{
    internal int ReadBuffer(string name, ScriptValueKind kind, void* data, int capacity)
    {
        int count = Transfer(name, kind, data, capacity, false);
        if (count > ActorBehavior.MaxPropertyElements)
        {
            throw new InvalidOperationException($"UE value {name} exceeds the transfer limit.");
        }
        return count;
    }

    internal void ReadExact(string name, ScriptValueKind kind, void* data, int count)
    {
        if (ReadBuffer(name, kind, data, count) != count)
        {
            throw new InvalidOperationException($"Unexpected UE value length for {name}.");
        }
    }

    internal void WriteBuffer(string name, ScriptValueKind kind, void* data, int count)
    {
        CheckEnabled();
        if ((uint)count > ActorBehavior.MaxPropertyElements)
        {
            throw new ArgumentOutOfRangeException(name, $"Cannot transfer more than {ActorBehavior.MaxPropertyElements} elements.");
        }
        if (Transfer(name, kind, data, count, true) != 0)
        {
            throw new InvalidOperationException($"Unexpected UE write result for {name}.");
        }
    }

    private int Transfer(string name, ScriptValueKind kind, void* data, int count, bool write)
    {
        var transfer = (delegate* unmanaged[Cdecl]<ulong, uint, int, int, void*, int, byte, int>)
            world.Function(ActorWorld.TransferScriptValueSlot);
        int result = transfer(owner, id, properties[name], (int)kind, data, count, write ? (byte)1 : (byte)0);
        if (result == -4)
        {
            throw new ArgumentException($"Invalid {kind} value for {name}.", name);
        }
        if (result < 0)
        {
            AActor.Check(result);
        }
        return result;
    }

    internal AActor? ResolveActor(ulong key)
    {
        return key == 0 ? null : world.FindActor(new ActorId(key));
    }
}

public abstract unsafe partial class ActorBehavior
{
    /// <summary>Maximum UTF-16 code units or array elements per live property.</summary>
    public const int MaxPropertyElements = 65536;

    protected string ReadString(string name)
    {
        const int capacity = 128;
        char* local = stackalloc char[capacity];
        int length = Native.ReadBuffer(name, ScriptValueKind.String, local, capacity);
        if (length <= capacity)
        {
            return new string(local, 0, length);
        }
        return string.Create(length, (Native, name), static (chars, state) =>
        {
            fixed (char* text = chars)
            {
                state.Native.ReadExact(state.name, ScriptValueKind.String, text, chars.Length);
            }
        });
    }

    protected void WriteString(string name, string value)
    {
        ArgumentNullException.ThrowIfNull(value);
        fixed (char* text = value)
        {
            Native.WriteBuffer(name, ScriptValueKind.String, text, value.Length);
        }
    }

    protected int[] ReadIntArray(string name)
    {
        int length = Native.ReadBuffer(name, ScriptValueKind.IntArray, null, 0);
        if (length == 0)
        {
            return [];
        }
        var values = new int[length];
        fixed (int* data = values)
        {
            Native.ReadExact(name, ScriptValueKind.IntArray, data, length);
        }
        return values;
    }

    protected void WriteIntArray(string name, int[] value)
    {
        ArgumentNullException.ThrowIfNull(value);
        fixed (int* data = value)
        {
            Native.WriteBuffer(name, ScriptValueKind.IntArray, data, value.Length);
        }
    }

    protected FVector ReadLiveVector(string name)
    {
        FVector value;
        Native.ReadExact(name, ScriptValueKind.Vector, &value, 3);
        return value;
    }

    protected void WriteLiveVector(string name, FVector value)
    {
        value.Validate();
        Native.WriteBuffer(name, ScriptValueKind.Vector, &value, 3);
    }

    protected AActor? ReadActorReference(string name)
    {
        ulong key;
        Native.ReadExact(name, ScriptValueKind.Actor, &key, 1);
        return Native.ResolveActor(key);
    }

    protected void WriteActorReference(string name, AActor? value)
    {
        ulong key = value?.Id.Key ?? 0;
        if (value != null && key == 0)
        {
            throw new ArgumentException("The actor has no UE identity.", name);
        }
        Native.WriteBuffer(name, ScriptValueKind.Actor, &key, 1);
    }

    protected byte ReadEnumByte(string name)
    {
        byte value;
        Native.ReadExact(name, ScriptValueKind.Enum, &value, 1);
        return value;
    }

    protected void WriteEnumByte(string name, byte value)
    {
        Native.WriteBuffer(name, ScriptValueKind.Enum, &value, 1);
    }
}
