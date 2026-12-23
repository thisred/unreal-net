namespace Orbit.Bindings;

/// <summary>A generated binding reads or writes one typed value within a synchronous call.</summary>
public readonly unsafe struct ScriptValue
{
    private readonly ScriptAccess _access;
    private readonly string? _name;
    private readonly ScriptFrame? _frame;
    private readonly int _index;

    internal ScriptValue(ScriptAccess access, string name)
    {
        _access = access;
        _name = name;
    }

    internal ScriptValue(ScriptAccess access, ScriptFrame frame, int index)
    {
        _access = access;
        _frame = frame;
        _index = index;
    }

    private string Name
    {
        get { return _name ?? $"argument {_index}"; }
    }

    private int ReadBuffer(ScriptValueKind kind, void* data, int capacity)
    {
        int count = Transfer(kind, data, capacity, false);
        if (count > ActorBehavior.MaxPropertyElements)
        {
            throw new InvalidOperationException($"UE value {Name} exceeds the transfer limit.");
        }
        return count;
    }

    private void ReadExact(ScriptValueKind kind, void* data, int count)
    {
        if (ReadBuffer(kind, data, count) != count)
        {
            throw new InvalidOperationException($"Unexpected UE value length for {Name}.");
        }
    }

    private void WriteBuffer(ScriptValueKind kind, void* data, int count)
    {
        if ((uint)count > ActorBehavior.MaxPropertyElements)
        {
            throw new ArgumentOutOfRangeException(Name, $"Cannot transfer more than {ActorBehavior.MaxPropertyElements} elements.");
        }
        if (Transfer(kind, data, count, true) != 0)
        {
            throw new InvalidOperationException($"Unexpected UE write result for {Name}.");
        }
    }

    private int Transfer(ScriptValueKind kind, void* data, int count, bool write)
    {
        int result = _frame != null
            ? _frame.Transfer(_index, kind, data, count, write)
            : _access.Transfer(_name!, kind, data, count, write);
        if (result == -4)
        {
            throw new ArgumentException($"Invalid {kind} value for {Name}.", Name);
        }
        if (result < 0)
        {
            AActor.Check(result);
        }
        return result;
    }

    public string ReadString()
    {
        const int capacity = 128;
        char* local = stackalloc char[capacity];
        int length = ReadBuffer(ScriptValueKind.String, local, capacity);
        if (length <= capacity)
        {
            return new string(local, 0, length);
        }
        return string.Create(length, this, static (chars, state) =>
        {
            fixed (char* text = chars)
            {
                state.ReadExact(ScriptValueKind.String, text, chars.Length);
            }
        });
    }

    public void WriteString(string value)
    {
        ArgumentNullException.ThrowIfNull(value);
        fixed (char* text = value)
        {
            WriteBuffer(ScriptValueKind.String, text, value.Length);
        }
    }

    public int[] ReadIntArray()
    {
        int length = ReadBuffer(ScriptValueKind.IntArray, null, 0);
        if (length == 0)
        {
            return [];
        }
        var values = new int[length];
        fixed (int* data = values)
        {
            ReadExact(ScriptValueKind.IntArray, data, length);
        }
        return values;
    }

    public void WriteIntArray(int[] value)
    {
        ArgumentNullException.ThrowIfNull(value);
        fixed (int* data = value)
        {
            WriteBuffer(ScriptValueKind.IntArray, data, value.Length);
        }
    }

    public FVector ReadLiveVector()
    {
        FVector value;
        ReadExact(ScriptValueKind.Vector, &value, 3);
        return value;
    }

    public void WriteLiveVector(FVector value)
    {
        value.Validate();
        WriteBuffer(ScriptValueKind.Vector, &value, 3);
    }

    public AActor? ReadActorReference()
    {
        ulong key;
        ReadExact(ScriptValueKind.Actor, &key, 1);
        return _access.ResolveActor(key);
    }

    public void WriteActorReference(AActor? value)
    {
        ulong key = value?.Id.Key ?? 0;
        if (value != null && key == 0)
        {
            throw new ArgumentException("The actor has no UE identity.", Name);
        }
        WriteBuffer(ScriptValueKind.Actor, &key, 1);
    }

    public UObject? ReadObjectReference()
    {
        ulong key;
        ReadExact(ScriptValueKind.Object, &key, 1);
        return _access.ResolveObject(key);
    }

    public void WriteObjectReference(UObject? value)
    {
        ulong key = _access.GetObjectKey(value);
        WriteBuffer(ScriptValueKind.Object, &key, 1);
    }

    public T ReadStruct<T, TCodec>() where T : struct where TCodec : IScriptStructCodec<T>
    {
        return ScriptStructReader.Decode<T, TCodec>(ReadStruct());
    }

    public void WriteStruct<T, TCodec>(T value) where T : struct where TCodec : IScriptStructCodec<T>
    {
        var writer = new ScriptStructWriter();
        TCodec.Write(writer, value);
        WriteStruct(writer.Bytes);
    }

    public T[] ReadStructArray<T, TCodec>() where T : struct where TCodec : IScriptStructCodec<T>
    {
        return ScriptStructReader.DecodeArray<T, TCodec>(ReadStruct(ScriptValueKind.StructArray));
    }

    public void WriteStructArray<T, TCodec>(T[] value) where T : struct where TCodec : IScriptStructCodec<T>
    {
        ArgumentNullException.ThrowIfNull(value);
        var writer = new ScriptStructWriter();
        writer.WriteArray<T, TCodec>(value);
        WriteStruct(writer.Bytes, ScriptValueKind.StructArray);
    }

    internal byte[] ReadStruct(ScriptValueKind kind = ScriptValueKind.Struct)
    {
        int length = ReadBuffer(kind, null, 0);
        var bytes = new byte[length];
        fixed (byte* data = bytes)
        {
            ReadExact(kind, data, length);
        }
        return bytes;
    }

    internal void WriteStruct(ReadOnlySpan<byte> bytes, ScriptValueKind kind = ScriptValueKind.Struct)
    {
        fixed (byte* data = bytes)
        {
            WriteBuffer(kind, data, bytes.Length);
        }
    }

    public byte ReadEnumByte()
    {
        byte value;
        ReadExact(ScriptValueKind.Enum, &value, 1);
        return value;
    }

    public void WriteEnumByte(byte value)
    {
        WriteBuffer(ScriptValueKind.Enum, &value, 1);
    }

    public int ReadInt32()
    {
        int value;
        ReadExact(ScriptValueKind.Int32, &value, 1);
        return value;
    }

    public void WriteInt32(int value)
    {
        WriteBuffer(ScriptValueKind.Int32, &value, 1);
    }

    public float ReadSingle()
    {
        float value;
        ReadExact(ScriptValueKind.Single, &value, 1);
        return value;
    }

    public void WriteSingle(float value)
    {
        WriteBuffer(ScriptValueKind.Single, &value, 1);
    }

    public bool ReadBoolean()
    {
        byte value;
        ReadExact(ScriptValueKind.Boolean, &value, 1);
        return value != 0;
    }

    public void WriteBoolean(bool value)
    {
        byte raw = value ? (byte)1 : (byte)0;
        WriteBuffer(ScriptValueKind.Boolean, &raw, 1);
    }
}
