using System.Buffers;
using System.Buffers.Binary;
using System.Text;

namespace Orbit.Bindings;

internal static class StructText
{
    internal static readonly UnicodeEncoding Utf16 = new(bigEndian: false, byteOrderMark: false, throwOnInvalidBytes: true);

    internal static void Validate(string text)
    {
        ArgumentNullException.ThrowIfNull(text);
        if (text.Contains('\0')) throw new ArgumentException("Embedded NUL in UE text.", nameof(text));
        Utf16.GetByteCount(text);
    }
}

// UE user-defined enums store the ordinal, even when the managed enum has gaps.
file static class StructEnum<T> where T : struct, Enum
{
    internal static readonly T[] Values = Enum.GetValues<T>();
}

/// <summary>The generator emits one codec per [UStruct] shared by live properties and call frames.</summary>
public interface IScriptStructCodec<T> where T : struct
{
    /// <summary>Opt in only when Write never retains or shares the writer, including on failure.</summary>
    static virtual bool SupportsWriterReuse { get { return false; } }

    static abstract T Read(ref ScriptStructReader reader);
    static abstract void Write(ScriptStructWriter writer, T value);
}

/// <summary>Generated code consumes members in ordinal name order, never in native memory layout order.</summary>
public ref partial struct ScriptStructReader
{
    private ReadOnlySpan<byte> _remaining;
    private readonly ScriptAccess _access;

    internal ScriptStructReader(ReadOnlySpan<byte> bytes, ScriptAccess access)
    {
        _remaining = bytes;
        _access = access;
    }

    internal static T Decode<T, TCodec>(ReadOnlySpan<byte> bytes, ScriptAccess access) where T : struct where TCodec : IScriptStructCodec<T>
    {
        var reader = new ScriptStructReader(bytes, access);
        var value = TCodec.Read(ref reader);
        reader.EnsureComplete();
        return value;
    }

    internal static T[] DecodeArray<T, TCodec>(ReadOnlySpan<byte> bytes, ScriptAccess access) where T : struct where TCodec : IScriptStructCodec<T>
    {
        var reader = new ScriptStructReader(bytes, access);
        var result = reader.ReadArrayBody<T, TCodec>();
        reader.EnsureComplete();
        return result;
    }

    public T[] ReadStructArray<T, TCodec>() where T : struct where TCodec : IScriptStructCodec<T>
    {
        Take(ScriptValueKind.StructArray, 0);
        return ReadArrayBody<T, TCodec>();
    }

    private T[] ReadArrayBody<T, TCodec>() where T : struct where TCodec : IScriptStructCodec<T>
    {
        int count = ReadRawInt32(ref _remaining);
        // Each non-empty element needs a length header and at least one tagged boolean.
        if ((uint)count > _remaining.Length / (sizeof(int) + 2))
        {
            throw new InvalidDataException("Invalid UE struct array count.");
        }
        var values = new T[count];
        for (int i = 0; i < count; i++)
        {
            int length = ReadRawInt32(ref _remaining);
            if ((uint)length > _remaining.Length)
            {
                throw new InvalidDataException("Invalid UE struct element length.");
            }
            values[i] = Decode<T, TCodec>(_remaining[..length], _access);
            _remaining = _remaining[length..];
        }
        return values;
    }

    private static int ReadRawInt32(ref ReadOnlySpan<byte> bytes)
    {
        if (!BinaryPrimitives.TryReadInt32LittleEndian(bytes, out int length))
        {
            throw new InvalidDataException("Truncated UE packet.");
        }
        bytes = bytes[sizeof(int)..];
        return length;
    }

    public readonly void EnsureComplete()
    {
        if (!_remaining.IsEmpty)
        {
            throw new InvalidDataException("Unexpected trailing UE struct data.");
        }
    }

    internal ReadOnlySpan<byte> Take(ScriptValueKind kind, int size)
    {
        if (_remaining.Length <= size || _remaining[0] != (byte)kind)
        {
            throw new InvalidDataException($"Expected a {kind} member in the UE struct.");
        }
        var value = _remaining.Slice(1, size);
        _remaining = _remaining[(size + 1)..];
        return value;
    }

    private ReadOnlySpan<byte> TakeElements(ScriptValueKind kind, int stride)
    {
        int count = BinaryPrimitives.ReadInt32LittleEndian(Take(kind, sizeof(int)));
        if ((uint)count > _remaining.Length / stride)
        {
            throw new InvalidDataException($"Invalid {kind} member length in the UE struct.");
        }
        var bytes = _remaining[..(count * stride)];
        _remaining = _remaining[bytes.Length..];
        return bytes;
    }

    public T ReadStruct<T, TCodec>() where T : struct where TCodec : IScriptStructCodec<T>
    {
        Take(ScriptValueKind.Struct, 0);
        return TCodec.Read(ref this);
    }

    public T ReadEnum<T>() where T : struct, Enum
    {
        int index = Take(ScriptValueKind.Enum, 1)[0];
        var values = StructEnum<T>.Values;
        return index < values.Length ? values[index] : throw new InvalidDataException($"Invalid {typeof(T).Name} ordinal.");
    }

    public UObject? ReadObjectReference()
    {
        return _access.ResolveObject(BinaryPrimitives.ReadUInt64LittleEndian(Take(ScriptValueKind.Object, sizeof(ulong))));
    }

    public AActor? ReadActorReference()
    {
        return _access.ResolveActor(BinaryPrimitives.ReadUInt64LittleEndian(Take(ScriptValueKind.Actor, sizeof(ulong))));
    }

    public T? ReadActorReference<T>() where T : AActor
    {
        return _access.ResolveActor<T>(BinaryPrimitives.ReadUInt64LittleEndian(Take(ScriptValueKind.Actor, sizeof(ulong))));
    }

    public T? ReadComponentReference<T>() where T : UActorComponent
    {
        return _access.ResolveComponent<T>(BinaryPrimitives.ReadUInt64LittleEndian(Take(ScriptValueKind.Component, sizeof(ulong))));
    }

    public int ReadInt32()
    {
        return BinaryPrimitives.ReadInt32LittleEndian(Take(ScriptValueKind.Int32, sizeof(int)));
    }

    public float ReadSingle()
    {
        float value = BinaryPrimitives.ReadSingleLittleEndian(Take(ScriptValueKind.Single, sizeof(float)));
        return float.IsFinite(value) ? value : throw new InvalidDataException("Invalid float in the UE struct.");
    }

    public bool ReadBoolean()
    {
        return Take(ScriptValueKind.Boolean, 1)[0] switch
        {
            0 => false,
            1 => true,
            _ => throw new InvalidDataException("Invalid bool in the UE struct.")
        };
    }

    public FVector ReadLiveVector()
    {
        var bytes = Take(ScriptValueKind.Vector, 3 * sizeof(double));
        var value = new FVector(BinaryPrimitives.ReadDoubleLittleEndian(bytes),
            BinaryPrimitives.ReadDoubleLittleEndian(bytes[8..]), BinaryPrimitives.ReadDoubleLittleEndian(bytes[16..]));
        value.Validate();
        return value;
    }

    public string ReadString()
    {
        var bytes = TakeElements(ScriptValueKind.String, sizeof(char));
        string text = StructText.Utf16.GetString(bytes);
        return !text.Contains('\0') ? text : throw new InvalidDataException("Embedded NUL in a UE struct string.");
    }

    public int[] ReadIntArray()
    {
        var bytes = TakeElements(ScriptValueKind.IntArray, sizeof(int));
        var values = new int[bytes.Length / sizeof(int)];
        for (int i = 0; i < values.Length; i++)
        {
            values[i] = BinaryPrimitives.ReadInt32LittleEndian(bytes[(i * sizeof(int))..]);
        }
        return values;
    }
}

/// <summary>Builds one bounded, little-endian UE struct value before writing the live property.</summary>
public sealed partial class ScriptStructWriter
{
    [ThreadStatic] private static ScriptStructWriter? s_cached;
    private const int Inactive = -1;

    private byte[] _buffer;
    private int _length;
    private ScriptAccess? _access;
    private readonly int _threadId;

    public ScriptStructWriter()
    {
        _buffer = new byte[64];
    }

    private ScriptStructWriter(int threadId)
    {
        _threadId = threadId;
        _buffer = ArrayPool<byte>.Shared.Rent(ActorBehavior.MaxPropertyElements);
    }

    internal static ScriptStructWriter Borrow(ScriptAccess access)
    {
        var writer = s_cached;
        if (writer == null)
        {
            s_cached = writer = new ScriptStructWriter(Environment.CurrentManagedThreadId);
        }
        else if (writer._length != Inactive)
        {
            // Reentrant calls must not overwrite the outer request or its response.
            writer = new ScriptStructWriter(Environment.CurrentManagedThreadId);
        }
        writer._length = 0;
        writer._access = access;
        return writer;
    }

    // A custom codec can retain the writer even if it throws. Never reactivate an escaped instance.
    private void DisableReuse()
    {
        if (s_cached == this)
        {
            s_cached = null;
        }
    }

    private void CheckAccess()
    {
        ObjectDisposedException.ThrowIf(_length == Inactive, this);
        if (_threadId != 0 && _threadId != Environment.CurrentManagedThreadId)
        {
            throw new InvalidOperationException("A borrowed UE writer is only valid on its calling thread.");
        }
    }

    internal void Release()
    {
        _access = null;
        _buffer.AsSpan(0, _length).Clear();
        _length = Inactive;
        if (s_cached != this)
        {
            var buffer = _buffer;
            _buffer = [];
            ArrayPool<byte>.Shared.Return(buffer);
        }
    }

    internal ReadOnlySpan<byte> Bytes
    {
        get
        {
            CheckAccess();
            return _buffer.AsSpan(0, _length);
        }
    }

    public void WriteStructArray<T, TCodec>(T[]? values) where T : struct where TCodec : IScriptStructCodec<T>
    {
        Append(ScriptValueKind.StructArray, 0);
        WriteArray<T, TCodec>(values ?? []);
    }

    internal void WriteArray<T, TCodec>(T[] values) where T : struct where TCodec : IScriptStructCodec<T>
    {
        BinaryPrimitives.WriteInt32LittleEndian(Reserve(sizeof(int)), values.Length);
        foreach (var value in values)
        {
            int offset = _length;
            Reserve(sizeof(int));
            WriteStructBody<T, TCodec>(value);
            // Growing the buffer can relocate it, so patch the length by index only after encoding.
            BinaryPrimitives.WriteInt32LittleEndian(_buffer.AsSpan(offset), _length - offset - sizeof(int));
        }
    }

    private Span<byte> Reserve(int size)
    {
        CheckAccess();
        if (size > ActorBehavior.MaxPropertyElements - _length)
        {
            throw new ArgumentOutOfRangeException(nameof(size), "UE struct exceeds the transfer limit.");
        }
        int end = _length + size;
        if (end > _buffer.Length)
        {
            Array.Resize(ref _buffer, Math.Min(ActorBehavior.MaxPropertyElements, Math.Max(end, _buffer.Length * 2)));
        }
        _length = end;
        var range = _buffer.AsSpan(end - size, size);
        range.Clear();
        return range;
    }

    internal Span<byte> Append(ScriptValueKind kind, int size)
    {
        var bytes = Reserve(size + 1);
        bytes[0] = (byte)kind;
        return bytes[1..];
    }

    private Span<byte> AppendElements(ScriptValueKind kind, int count, int stride)
    {
        ArgumentOutOfRangeException.ThrowIfGreaterThan(count, ActorBehavior.MaxPropertyElements / stride);
        var bytes = Append(kind, sizeof(int) + count * stride);
        BinaryPrimitives.WriteInt32LittleEndian(bytes, count);
        return bytes[sizeof(int)..];
    }

    public void WriteStruct<T, TCodec>(T value) where T : struct where TCodec : IScriptStructCodec<T>
    {
        Append(ScriptValueKind.Struct, 0);
        WriteStructBody<T, TCodec>(value);
    }

    internal void WriteStructBody<T, TCodec>(T value) where T : struct where TCodec : IScriptStructCodec<T>
    {
        if (!TCodec.SupportsWriterReuse)
        {
            DisableReuse();
        }
        TCodec.Write(this, value);
    }

    public void WriteEnum<T>(T value) where T : struct, Enum
    {
        int index = Array.IndexOf(StructEnum<T>.Values, value);
        if ((uint)index >= byte.MaxValue)
        {
            throw new ArgumentOutOfRangeException(nameof(value), $"Invalid {typeof(T).Name} value.");
        }
        Append(ScriptValueKind.Enum, 1)[0] = (byte)index;
    }

    public void WriteObjectReference(UObject? value)
    {
        var access = _access ?? throw new InvalidOperationException("An object reference requires a bound UE world.");
        BinaryPrimitives.WriteUInt64LittleEndian(Append(ScriptValueKind.Object, sizeof(ulong)), access.GetObjectKey(value));
    }

    public void WriteActorReference<T>(T? value) where T : AActor => WriteActorReference((AActor?)value);

    public void WriteActorReference(AActor? value)
    {
        var access = _access ?? throw new InvalidOperationException("An actor reference requires a bound UE world.");
        BinaryPrimitives.WriteUInt64LittleEndian(Append(ScriptValueKind.Actor, sizeof(ulong)), access.GetActorKey(value));
    }

    public void WriteComponentReference<T>(T? value) where T : UActorComponent
    {
        var access = _access ?? throw new InvalidOperationException("A component reference requires a bound UE world.");
        ulong key = access.GetComponentKey(value);
        BinaryPrimitives.WriteUInt64LittleEndian(Append(ScriptValueKind.Component, sizeof(ulong)), key);
    }

    public void WriteInt32(int value)
    {
        BinaryPrimitives.WriteInt32LittleEndian(Append(ScriptValueKind.Int32, sizeof(int)), value);
    }

    public void WriteSingle(float value)
    {
        if (!float.IsFinite(value))
        {
            throw new ArgumentOutOfRangeException(nameof(value), "Expected a finite float.");
        }
        BinaryPrimitives.WriteSingleLittleEndian(Append(ScriptValueKind.Single, sizeof(float)), value);
    }

    public void WriteBoolean(bool value)
    {
        Append(ScriptValueKind.Boolean, 1)[0] = value ? (byte)1 : (byte)0;
    }

    public void WriteLiveVector(FVector value)
    {
        value.Validate();
        var bytes = Append(ScriptValueKind.Vector, 3 * sizeof(double));
        BinaryPrimitives.WriteDoubleLittleEndian(bytes, value.X);
        BinaryPrimitives.WriteDoubleLittleEndian(bytes[8..], value.Y);
        BinaryPrimitives.WriteDoubleLittleEndian(bytes[16..], value.Z);
    }

    public void WriteString(string? value)
    {
        var text = value.AsSpan();
        if (text.Contains('\0'))
        {
            throw new ArgumentException("Embedded NUL in a UE struct string.", nameof(value));
        }
        var bytes = AppendElements(ScriptValueKind.String, text.Length, sizeof(char));
        StructText.Utf16.GetBytes(text, bytes);
    }

    public void WriteIntArray(int[]? value)
    {
        var values = value.AsSpan();
        var bytes = AppendElements(ScriptValueKind.IntArray, values.Length, sizeof(int));
        for (int i = 0; i < values.Length; i++)
        {
            BinaryPrimitives.WriteInt32LittleEndian(bytes[(i * sizeof(int))..], values[i]);
        }
    }
}
