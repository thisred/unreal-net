using System.Buffers.Binary;
using System.Text;

namespace Orbit.Bindings;

file static class StructText
{
    internal static readonly UnicodeEncoding Utf16 = new(bigEndian: false, byteOrderMark: false, throwOnInvalidBytes: true);
}

/// <summary>The generator emits one codec per [UStruct] shared by live properties and call frames.</summary>
public interface IScriptStructCodec<T> where T : struct
{
    static abstract T Read(ref ScriptStructReader reader);
    static abstract void Write(ScriptStructWriter writer, T value);
}

/// <summary>Generated code consumes members in ordinal name order, never in native memory layout order.</summary>
public ref struct ScriptStructReader
{
    private ReadOnlySpan<byte> _remaining;

    internal ScriptStructReader(ReadOnlySpan<byte> bytes)
    {
        _remaining = bytes;
    }

    internal static T Decode<T, TCodec>(ReadOnlySpan<byte> bytes) where T : struct where TCodec : IScriptStructCodec<T>
    {
        var reader = new ScriptStructReader(bytes);
        var value = TCodec.Read(ref reader);
        reader.EnsureComplete();
        return value;
    }

    internal static T[] DecodeArray<T, TCodec>(ReadOnlySpan<byte> bytes) where T : struct where TCodec : IScriptStructCodec<T>
    {
        int count = ReadLength(ref bytes);
        // Each non-empty element needs a length header and at least one tagged boolean.
        if ((uint)count > bytes.Length / (sizeof(int) + 2))
        {
            throw new InvalidDataException("Invalid UE struct array count.");
        }
        var values = new T[count];
        for (int i = 0; i < count; i++)
        {
            int length = ReadLength(ref bytes);
            if ((uint)length > bytes.Length)
            {
                throw new InvalidDataException("Invalid UE struct element length.");
            }
            values[i] = Decode<T, TCodec>(bytes[..length]);
            bytes = bytes[length..];
        }
        if (!bytes.IsEmpty)
        {
            throw new InvalidDataException("Unexpected trailing UE struct array data.");
        }
        return values;
    }

    private static int ReadLength(ref ReadOnlySpan<byte> bytes)
    {
        if (!BinaryPrimitives.TryReadInt32LittleEndian(bytes, out int length))
        {
            throw new InvalidDataException("Truncated UE struct array.");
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

    private ReadOnlySpan<byte> Take(ScriptValueKind kind, int size)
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
public sealed class ScriptStructWriter
{
    private byte[] _buffer = new byte[64];
    private int _length;

    internal ReadOnlySpan<byte> Bytes
    {
        get { return _buffer.AsSpan(0, _length); }
    }

    internal void WriteArray<T, TCodec>(T[] values) where T : struct where TCodec : IScriptStructCodec<T>
    {
        BinaryPrimitives.WriteInt32LittleEndian(Reserve(sizeof(int)), values.Length);
        foreach (var value in values)
        {
            int offset = _length;
            Reserve(sizeof(int));
            TCodec.Write(this, value);
            // Growing the buffer can relocate it, so patch the length by index only after encoding.
            BinaryPrimitives.WriteInt32LittleEndian(_buffer.AsSpan(offset), _length - offset - sizeof(int));
        }
    }

    private Span<byte> Reserve(int size)
    {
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
        return _buffer.AsSpan(end - size, size);
    }

    private Span<byte> Append(ScriptValueKind kind, int size)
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
