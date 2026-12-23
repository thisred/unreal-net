using System.Buffers.Binary;

namespace Orbit.Bindings;

public abstract partial class ActorBehavior
{
    protected Dictionary<int, int> ReadIntMap(string name)
    {
        return new ScriptValue(Native, name).ReadIntMap();
    }

    protected void WriteIntMap(string name, Dictionary<int, int> value)
    {
        new ScriptValue(Native, name).WriteIntMap(value);
    }

    protected HashSet<int> ReadIntSet(string name)
    {
        return new ScriptValue(Native, name).ReadIntSet();
    }

    protected void WriteIntSet(string name, HashSet<int> value)
    {
        new ScriptValue(Native, name).WriteIntSet(value);
    }
}

public readonly partial struct ScriptValue
{
    public Dictionary<int, int> ReadIntMap()
    {
        return ReadPacket(ScriptValueKind.IntMap, static (bytes, access) =>
        {
            var reader = new ScriptStructReader(bytes, access);
            var value = reader.ReadMapBody();
            reader.EnsureComplete();
            return value;
        });
    }

    public void WriteIntMap(Dictionary<int, int> value)
    {
        ArgumentNullException.ThrowIfNull(value);
        WritePacket(ScriptValueKind.IntMap, value, static (writer, entries) => writer.WriteMapBody(entries));
    }

    public HashSet<int> ReadIntSet()
    {
        return ReadPacket(ScriptValueKind.IntSet, static (bytes, access) =>
        {
            var reader = new ScriptStructReader(bytes, access);
            var value = reader.ReadSetBody();
            reader.EnsureComplete();
            return value;
        });
    }

    public void WriteIntSet(HashSet<int> value)
    {
        ArgumentNullException.ThrowIfNull(value);
        WritePacket(ScriptValueKind.IntSet, value, static (writer, entries) => writer.WriteSetBody(entries));
    }
}

public ref partial struct ScriptStructReader
{
    public Dictionary<int, int> ReadIntMap()
    {
        Take(ScriptValueKind.IntMap, 0);
        return ReadMapBody();
    }

    public HashSet<int> ReadIntSet()
    {
        Take(ScriptValueKind.IntSet, 0);
        return ReadSetBody();
    }

    internal int ReadCount(int stride)
    {
        int count = ReadRawInt32(ref _remaining);
        return (uint)count <= _remaining.Length / stride ? count :
            throw new InvalidDataException("Invalid UE collection size.");
    }

    private int ReadKey(int index, int previous)
    {
        int key = ReadRawInt32(ref _remaining);
        if (index > 0 && key <= previous)
        {
            throw new InvalidDataException("UE collection keys must be strictly increasing.");
        }
        return key;
    }

    internal Dictionary<int, int> ReadMapBody()
    {
        int count = ReadCount(2 * sizeof(int));
        var entries = new Dictionary<int, int>(count);
        int key = 0;
        for (int i = 0; i < count; i++)
        {
            key = ReadKey(i, key);
            entries.Add(key, ReadRawInt32(ref _remaining));
        }
        return entries;
    }

    internal HashSet<int> ReadSetBody()
    {
        int count = ReadCount(sizeof(int));
        var entries = new HashSet<int>(count);
        int key = 0;
        for (int i = 0; i < count; i++)
        {
            key = ReadKey(i, key);
            entries.Add(key);
        }
        return entries;
    }
}

public sealed partial class ScriptStructWriter
{
    public void WriteIntMap(Dictionary<int, int>? value)
    {
        Append(ScriptValueKind.IntMap, 0);
        WriteMapBody(value);
    }

    public void WriteIntSet(HashSet<int>? value)
    {
        Append(ScriptValueKind.IntSet, 0);
        WriteSetBody(value);
    }

    internal void WriteMapBody(Dictionary<int, int>? value)
    {
        WriteOrderedKeys(value?.Keys, value);
    }

    internal void WriteSetBody(HashSet<int>? value)
    {
        WriteOrderedKeys(value, null);
    }

    private void WriteOrderedKeys(ICollection<int>? source, Dictionary<int, int>? values)
    {
        int count = source?.Count ?? 0;
        int stride = values == null ? sizeof(int) : 2 * sizeof(int);
        ArgumentOutOfRangeException.ThrowIfGreaterThan(count, ActorBehavior.MaxPropertyElements / stride);
        var bytes = Reserve(sizeof(int) + count * stride);
        BinaryPrimitives.WriteInt32LittleEndian(bytes, count);
        if (count == 0)
        {
            return;
        }
        int[] keys = source!.ToArray();
        Array.Sort(keys);
        for (int i = 0; i < keys.Length; i++)
        {
            if (i > 0 && keys[i] == keys[i - 1])
            {
                throw new ArgumentException("Duplicate UE collection key.", nameof(source));
            }
            var entry = bytes[(sizeof(int) + i * stride)..];
            BinaryPrimitives.WriteInt32LittleEndian(entry, keys[i]);
            if (values != null)
            {
                BinaryPrimitives.WriteInt32LittleEndian(entry[sizeof(int)..], values[keys[i]]);
            }
        }
    }
}
