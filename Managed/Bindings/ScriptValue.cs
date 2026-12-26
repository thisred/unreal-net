using System.Buffers;

namespace Orbit.Bindings;

/// <summary>A generated binding reads or writes one typed value within a synchronous call.</summary>
public readonly unsafe partial struct ScriptValue
{
    private readonly ScriptAccess _access;
    private readonly string? _name;
    private readonly ScriptFrame? _frame;
    private readonly int _index;
    private readonly uint _generation;

    internal ScriptValue(ScriptAccess access, string name)
    {
        _access = access;
        _name = name;
    }

    internal ScriptValue(ScriptAccess access, ScriptFrame frame, int index, uint generation)
    {
        _access = access;
        _frame = frame;
        _index = index;
        _generation = generation;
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
            ? _frame.Transfer(_generation, _index, kind, data, count, write)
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
        string? candidate = _frame?.GetStrings(false)?[_index];
        if (length <= capacity)
        {
            return MatchString(new ReadOnlySpan<char>(local, length), candidate);
        }
        if (candidate?.Length == length)
        {
            char[] buffer = ArrayPool<char>.Shared.Rent(length);
            try
            {
                fixed (char* text = buffer)
                {
                    ReadExact(ScriptValueKind.String, text, length);
                }
                return MatchString(buffer.AsSpan(0, length), candidate);
            }
            finally
            {
                ArrayPool<char>.Shared.Return(buffer, clearArray: true);
            }
        }
        return string.Create(length, this, static (chars, state) =>
        {
            fixed (char* text = chars)
            {
                state.ReadExact(ScriptValueKind.String, text, chars.Length);
            }
        });
    }

    private static string MatchString(ReadOnlySpan<char> text, string? candidate)
    {
        // Blueprint may have replaced a string without changing its UTF-16 length.
        return candidate != null && text.SequenceEqual(candidate) ? candidate : new string(text);
    }

    public void WriteString(string value)
    {
        ArgumentNullException.ThrowIfNull(value);
        fixed (char* text = value)
        {
            WriteBuffer(ScriptValueKind.String, text, value.Length);
        }
        if (_frame?.GetStrings(true) is { } strings)
        {
            strings[_index] = value;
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

    public T? ReadActorReference<T>() where T : AActor
    {
        ulong key;
        ReadExact(ScriptValueKind.Actor, &key, 1);
        return _access.ResolveActor<T>(key);
    }

    public void WriteActorReference<T>(T? value) where T : AActor => WriteActorReference((AActor?)value);

    public void WriteActorReference(AActor? value)
    {
        ulong key = _access.GetActorKey(value);
        WriteBuffer(ScriptValueKind.Actor, &key, 1);
    }

    public T? ReadComponentReference<T>() where T : UActorComponent
    {
        ulong key;
        ReadExact(ScriptValueKind.Component, &key, 1);
        return _access.ResolveComponent<T>(key);
    }

    public void WriteComponentReference<T>(T? value) where T : UActorComponent
    {
        ulong key = _access.GetComponentKey(value);
        WriteBuffer(ScriptValueKind.Component, &key, 1);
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
        return ReadPacket(ScriptValueKind.Struct, ScriptStructReader.Decode<T, TCodec>);
    }

    public void WriteStruct<T, TCodec>(T value) where T : struct where TCodec : IScriptStructCodec<T>
    {
        WritePacket(ScriptValueKind.Struct, value, static (writer, item) => writer.WriteStructBody<T, TCodec>(item));
    }

    public T[] ReadStructArray<T, TCodec>() where T : struct where TCodec : IScriptStructCodec<T>
    {
        return ReadPacket(ScriptValueKind.StructArray, ScriptStructReader.DecodeArray<T, TCodec>);
    }

    public void WriteStructArray<T, TCodec>(T[] value) where T : struct where TCodec : IScriptStructCodec<T>
    {
        ArgumentNullException.ThrowIfNull(value);
        WritePacket(ScriptValueKind.StructArray, value, static (writer, items) => writer.WriteArray<T, TCodec>(items));
    }

    internal byte[] ReadStruct()
    {
        // ReadScriptStruct returns a reader that outlives the transfer.
        return ReadPacket(ScriptValueKind.Struct, static (bytes, _) => bytes.ToArray());
    }

    private TResult ReadPacket<TResult>(ScriptValueKind kind, Func<ReadOnlySpan<byte>, ScriptAccess, TResult> decode)
    {
        // A length probe would encode the entire live UE property again.
        const int capacity = ActorBehavior.MaxPropertyElements;
        var bytes = ArrayPool<byte>.Shared.Rent(capacity);
        int length = 0;
        try
        {
            fixed (byte* data = bytes)
            {
                length = ReadBuffer(kind, data, capacity);
            }
            return decode(bytes.AsSpan(0, length), _access);
        }
        finally
        {
            bytes.AsSpan(0, length).Clear();
            ArrayPool<byte>.Shared.Return(bytes);
        }
    }

    private void WritePacket<T>(ScriptValueKind kind, T value, Action<ScriptStructWriter, T> encode)
    {
        var writer = ScriptStructWriter.Borrow(_access);
        try
        {
            encode(writer, value);
            WriteStruct(writer.Bytes, kind);
        }
        finally
        {
            writer.Release();
        }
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

    public double ReadDouble()
    {
        double value;
        ReadExact(ScriptValueKind.Double, &value, 1);
        return double.IsFinite(value) ? value : throw new InvalidDataException($"Non-finite UE double for {Name}.");
    }

    public void WriteDouble(double value)
    {
        if (!double.IsFinite(value)) throw new ArgumentOutOfRangeException(nameof(value), "Expected a finite double.");
        WriteBuffer(ScriptValueKind.Double, &value, 1);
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
