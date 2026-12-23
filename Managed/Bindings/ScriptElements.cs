using System.Buffers.Binary;
using System.ComponentModel;
using System.Diagnostics.CodeAnalysis;
using System.Runtime.CompilerServices;

namespace Orbit.Bindings;

public abstract partial class ActorBehavior
{
    [EditorBrowsable(EditorBrowsableState.Never)]
    protected LivePath OpenPath(string name)
    {
        return new LivePath(Native, name, LifetimeToken);
    }

    protected LiveMap<TKey, TValue, TKeyCodec, TValueCodec> OpenMap<TKey, TValue, TKeyCodec, TValueCodec>(string name)
        where TKey : notnull where TKeyCodec : IScriptElement<TKey> where TValueCodec : IScriptElement<TValue>
    {
        return new(OpenPath(name));
    }

    protected LiveSet<T, TCodec> OpenSet<T, TCodec>(string name) where TCodec : IScriptElement<T>
    {
        return new(OpenPath(name));
    }

    protected LiveArray<T, TCodec> OpenArray<T, TCodec>(string name) where TCodec : IScriptElement<T>
    {
        return new(OpenPath(name));
    }
}

/// <summary>A live UE map. Keys and values use the same codecs as the snapshot property.</summary>
public readonly struct LiveMap<TKey, TValue, TKeyCodec, TValueCodec>
    where TKey : notnull where TKeyCodec : IScriptElement<TKey> where TValueCodec : IScriptElement<TValue>
{
    private readonly LivePath _field;

    internal LiveMap(LivePath field)
    {
        _field = field;
    }

    public int Count
    {
        get { return _field.Count; }
    }

    public TValue this[TKey key]
    {
        get { return TryGetValue(key, out var value) ? value : throw new KeyNotFoundException(); }
        set { Set(key, value); }
    }

    [EditorBrowsable(EditorBrowsableState.Never)]
    public LivePath ElementPath(TKey key)
    {
        return _field.Select<TKey, TKeyCodec>(key);
    }

    public bool ContainsKey(TKey key)
    {
        return _field.Apply<TKey, TKeyCodec>(ElementOp.Contains, key);
    }

    public bool TryGetValue(TKey key, [MaybeNullWhen(false)] out TValue value)
    {
        return _field.TryGet<TKey, TValue, TKeyCodec, TValueCodec>(key, out value);
    }

    public bool TryAdd(TKey key, TValue value)
    {
        return _field.Apply<TKey, TValue, TKeyCodec, TValueCodec>(ElementOp.Add, key, value);
    }

    public bool TryUpdate(TKey key, TValue value)
    {
        return _field.Apply<TKey, TValue, TKeyCodec, TValueCodec>(ElementOp.Update, key, value);
    }

    /// <summary>Adds a new entry or replaces the existing value.</summary>
    public void Set(TKey key, TValue value)
    {
        if (!_field.Apply<TKey, TValue, TKeyCodec, TValueCodec>(ElementOp.Upsert, key, value))
        {
            throw new InvalidOperationException("UE could not set the map entry.");
        }
    }

    public bool Remove(TKey key)
    {
        return _field.Apply<TKey, TKeyCodec>(ElementOp.Remove, key);
    }
}

/// <summary>A live UE set. Uniqueness is evaluated by the reflected UE property.</summary>
public readonly struct LiveSet<T, TCodec> where TCodec : IScriptElement<T>
{
    private readonly LivePath _field;

    internal LiveSet(LivePath field)
    {
        _field = field;
    }

    public int Count
    {
        get { return _field.Count; }
    }

    public bool Contains(T item)
    {
        return _field.Apply<T, TCodec>(ElementOp.Contains, item);
    }

    public bool Add(T item)
    {
        return _field.Apply<T, TCodec>(ElementOp.Add, item);
    }

    /// <summary>Replaces an existing element only if the replacement is absent.</summary>
    public bool TryReplace(T current, T replacement)
    {
        return _field.Apply<T, T, TCodec, TCodec>(ElementOp.Update, current, replacement);
    }

    public bool Remove(T item)
    {
        return _field.Apply<T, TCodec>(ElementOp.Remove, item);
    }
}

/// <summary>A live UE array. Each lookup returns an independent value at the current index.</summary>
public readonly struct LiveArray<T, TCodec> where TCodec : IScriptElement<T>
{
    private readonly LivePath _field;

    internal LiveArray(LivePath field)
    {
        _field = field;
    }

    public int Count
    {
        get { return _field.Count; }
    }

    public T this[int index]
    {
        get { return TryGet(index, out var value) ? value : throw new ArgumentOutOfRangeException(nameof(index)); }
        set { Set(index, value); }
    }

    [EditorBrowsable(EditorBrowsableState.Never)]
    public LivePath ElementPath(int index)
    {
        return _field.Select<int, ScriptContainers.Integer>(index);
    }

    public bool TryGet(int index, [MaybeNullWhen(false)] out T value)
    {
        return _field.TryGet<int, T, ScriptContainers.Integer, TCodec>(index, out value);
    }

    public bool TrySet(int index, T value)
    {
        return _field.Apply<int, T, ScriptContainers.Integer, TCodec>(ElementOp.Update, index, value);
    }

    public void Set(int index, T value)
    {
        if (!TrySet(index, value))
        {
            throw new ArgumentOutOfRangeException(nameof(index));
        }
    }

    public void Add(T value)
    {
        if (!_field.Apply<T, TCodec>(ElementOp.Add, value))
        {
            throw new InvalidOperationException("UE could not append the array element.");
        }
    }

    public bool RemoveAt(int index)
    {
        return _field.Apply<int, ScriptContainers.Integer>(ElementOp.Remove, index);
    }
}

internal enum ElementOp
{
    Count = 1,
    Contains = 2,
    Get = 3,
    Add = 4,
    Update = 5,
    Remove = 6,
    Upsert = 7
}

/// <summary>Generated paths address a property by member ordinals and current container keys, never by native addresses.</summary>
[EditorBrowsable(EditorBrowsableState.Never)]
public readonly struct LivePath
{
    private readonly ScriptAccess _access;
    private readonly string _name;
    private readonly CancellationToken _lifetime;
    private readonly ScriptStructWriter.ElementPath _path;

    internal LivePath(ScriptAccess access, string name, CancellationToken lifetime, ScriptStructWriter.ElementPath path = default)
    {
        _access = access;
        _name = name;
        _lifetime = lifetime;
        _path = path;
    }

    public LivePath Member(int ordinal)
    {
        return new(_access, _name, _lifetime, _path.Member(ordinal));
    }

    internal LivePath Select<TKey, TKeyCodec>(TKey key) where TKeyCodec : IScriptElement<TKey>
    {
        return new(_access, _name, _lifetime, _path.Select<TKey, TKeyCodec>(key));
    }

    public LiveMap<TKey, TValue, TKeyCodec, TValueCodec> OpenMap<TKey, TValue, TKeyCodec, TValueCodec>()
        where TKey : notnull where TKeyCodec : IScriptElement<TKey> where TValueCodec : IScriptElement<TValue>
    {
        return new(this);
    }

    public LiveSet<T, TCodec> OpenSet<T, TCodec>() where TCodec : IScriptElement<T>
    {
        return new(this);
    }

    public LiveArray<T, TCodec> OpenArray<T, TCodec>() where TCodec : IScriptElement<T>
    {
        return new(this);
    }

    internal int Count
    {
        get
        {
            using var request = Begin();
            if (!request.TryRead<int, ScriptContainers.Integer>(ElementOp.Count, out int count) ||
                (uint)count > ActorBehavior.MaxPropertyElements)
            {
                throw new InvalidDataException("Invalid UE collection count.");
            }
            return count;
        }
    }

    internal bool TryGet<TKey, TValue, TKeyCodec, TValueCodec>(TKey key, [MaybeNullWhen(false)] out TValue value)
        where TKeyCodec : IScriptElement<TKey> where TValueCodec : IScriptElement<TValue>
    {
        using var request = Begin();
        request.Writer.WriteElement<TKey, TKeyCodec>(key);
        return request.TryRead<TValue, TValueCodec>(ElementOp.Get, out value);
    }

    internal bool Apply<T, TCodec>(ElementOp op, T item) where TCodec : IScriptElement<T>
    {
        using var request = Begin();
        request.Writer.WriteElement<T, TCodec>(item);
        return request.Apply(op);
    }

    internal bool Apply<TKey, TValue, TKeyCodec, TValueCodec>(ElementOp op, TKey key, TValue value)
        where TKeyCodec : IScriptElement<TKey> where TValueCodec : IScriptElement<TValue>
    {
        using var request = Begin();
        request.Writer.WriteElement<TKey, TKeyCodec>(key);
        request.Writer.WriteElement<TValue, TValueCodec>(value);
        return request.Apply(op);
    }

    private ScriptStructWriter.ElementRequest Begin()
    {
        ObjectDisposedException.ThrowIf(_access == null || _lifetime.IsCancellationRequested, typeof(LivePath));
        return new ScriptStructWriter.ElementRequest(_access, _name, _lifetime, _path);
    }
}

public sealed partial class ScriptStructWriter
{
    // Kind 16 prefixes the usual kind 15 payload with a count and ordinal/key steps.
    internal readonly struct ElementPath
    {
        private const int MaxDepth = 32;
        private readonly Prefix? _prefix;
        private readonly ulong _members;
        private readonly int _index;
        private readonly byte _indexAt;
        private readonly byte _memberCount;
        internal byte Depth { get; }

        private ElementPath(byte depth, Prefix? prefix, ulong members = 0, byte memberCount = 0, int index = 0, byte indexAt = 0)
        {
            ArgumentOutOfRangeException.ThrowIfGreaterThan((int)depth, MaxDepth);
            Depth = depth;
            _prefix = prefix;
            _members = members;
            _memberCount = memberCount;
            _index = index;
            _indexAt = indexAt;
        }

        internal ElementPath Member(int ordinal)
        {
            ArgumentOutOfRangeException.ThrowIfNegative(ordinal);
            // Keep short field chains and a single integer key inline, regardless of that key's position.
            if (ordinal <= byte.MaxValue && _memberCount < sizeof(ulong))
            {
                ulong members = _members | ((ulong)ordinal << (8 * _memberCount));
                return new((byte)(Depth + 1), _prefix, members, (byte)(_memberCount + 1), _index, _indexAt);
            }
            return new((byte)(Depth + 1), new MemberPrefix(this, ordinal));
        }

        internal ElementPath Select<TKey, TKeyCodec>(TKey key) where TKeyCodec : IScriptElement<TKey>
        {
            if (_indexAt == 0 && typeof(TKey) == typeof(int) && typeof(TKeyCodec) == typeof(ScriptContainers.Integer))
            {
                int index = Unsafe.As<TKey, int>(ref key);
                return new((byte)(Depth + 1), _prefix, _members, _memberCount, index, (byte)(_memberCount + 1));
            }
            return new((byte)(Depth + 1), new KeyPrefix<TKey, TKeyCodec>(this, key));
        }

        private abstract class Prefix
        {
            internal abstract void Write(ScriptStructWriter writer);
        }

        private sealed class MemberPrefix(ElementPath parent, int ordinal) : Prefix
        {
            internal override void Write(ScriptStructWriter writer)
            {
                parent.Write(writer);
                WriteMember(writer, ordinal);
            }
        }

        private sealed class KeyPrefix<TKey, TKeyCodec>(ElementPath parent, TKey key) : Prefix where TKeyCodec : IScriptElement<TKey>
        {
            internal override void Write(ScriptStructWriter writer)
            {
                parent.Write(writer);
                writer.Reserve(1)[0] = 2;
                writer.WriteElement<TKey, TKeyCodec>(key);
            }
        }

        private static void WriteMember(ScriptStructWriter writer, int ordinal)
        {
            var bytes = writer.Reserve(1 + sizeof(int));
            bytes[0] = 1;
            BinaryPrimitives.WriteInt32LittleEndian(bytes[1..], ordinal);
        }

        internal void Write(ScriptStructWriter writer)
        {
            _prefix?.Write(writer);
            ulong members = _members;
            int count = _memberCount + (_indexAt == 0 ? 0 : 1);
            for (int i = 1; i <= count; i++)
            {
                if (i == _indexAt)
                {
                    writer.Reserve(1)[0] = 2;
                    writer.WriteInt32(_index);
                    continue;
                }
                WriteMember(writer, (byte)members);
                members >>= 8;
            }
        }
    }

    // The native reply overwrites the request prefix.
    internal readonly ref struct ElementRequest
    {
        private const int HeaderSize = 2 * sizeof(int);
        private readonly ScriptAccess _access;
        private readonly string _name;
        private readonly CancellationToken _lifetime;
        private readonly ScriptValueKind _kind;
        internal ScriptStructWriter Writer { get; }

        internal ElementRequest(ScriptAccess access, string name, CancellationToken lifetime, ElementPath path)
        {
            _access = access;
            _name = name;
            _lifetime = lifetime;
            _kind = path.Depth == 0 ? ScriptValueKind.Element : ScriptValueKind.NestedElement;
            Writer = Borrow(access);
            Writer.Reserve(HeaderSize);
            if (path.Depth != 0)
            {
                try
                {
                    Writer.Reserve(1)[0] = path.Depth;
                    path.Write(Writer);
                }
                catch
                {
                    Writer.Release();
                    throw;
                }
            }
        }

        private unsafe int Send(ElementOp op)
        {
            ObjectDisposedException.ThrowIf(_lifetime.IsCancellationRequested, typeof(LivePath));
            var buffer = Writer._buffer;
            BinaryPrimitives.WriteInt32LittleEndian(buffer, (int)op);
            BinaryPrimitives.WriteInt32LittleEndian(buffer.AsSpan(sizeof(int)), Writer._length - HeaderSize);
            int result;
            fixed (byte* data = buffer)
            {
                result = _access.Transfer(_name, _kind, data, ActorBehavior.MaxPropertyElements, op >= ElementOp.Add);
            }
            if (result == -5 && _kind == ScriptValueKind.NestedElement)
            {
                throw new KeyNotFoundException($"A parent key or index in {_name} no longer exists.");
            }
            if (result == -4)
            {
                throw new ArgumentException($"Invalid UE element operation {op} for {_name}.", _name);
            }
            if (result < 0)
            {
                AActor.Check(result);
            }
            if (result > ActorBehavior.MaxPropertyElements)
            {
                throw new InvalidDataException("Oversized UE element reply.");
            }
            Writer._length = Math.Max(Writer._length, result);
            return result;
        }

        internal bool Apply(ElementOp op)
        {
            return Send(op) switch
            {
                0 => false,
                1 => true,
                _ => throw new InvalidDataException("Invalid UE element status.")
            };
        }

        internal bool TryRead<T, TCodec>(ElementOp op, [MaybeNullWhen(false)] out T value)
            where TCodec : IScriptElement<T>
        {
            int length = Send(op);
            if (length == 0)
            {
                value = default;
                return false;
            }
            if (length < 2)
            {
                throw new InvalidDataException("Incomplete UE element reply.");
            }
            var reader = new ScriptStructReader(Writer._buffer.AsSpan(0, length), _access);
            value = TCodec.Read(ref reader);
            reader.EnsureComplete();
            return true;
        }

        public void Dispose()
        {
            Writer.Release();
        }
    }
}
