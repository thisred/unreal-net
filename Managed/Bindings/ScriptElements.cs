using System.Buffers.Binary;
using System.Diagnostics.CodeAnalysis;

namespace Orbit.Bindings;

public abstract partial class ActorBehavior
{
    protected LiveMap<TKey, TValue, TKeyCodec, TValueCodec> OpenMap<TKey, TValue, TKeyCodec, TValueCodec>(string name)
        where TKey : notnull where TKeyCodec : IScriptElement<TKey> where TValueCodec : IScriptElement<TValue>
    {
        return new(new LiveCollection(Native, name, LifetimeToken));
    }

    protected LiveSet<T, TCodec> OpenSet<T, TCodec>(string name) where TCodec : IScriptElement<T>
    {
        return new(new LiveCollection(Native, name, LifetimeToken));
    }

    protected LiveArray<T, TCodec> OpenArray<T, TCodec>(string name) where TCodec : IScriptElement<T>
    {
        return new(new LiveCollection(Native, name, LifetimeToken));
    }
}

/// <summary>A live UE map. Keys and values use the same codecs as the snapshot property.</summary>
public readonly struct LiveMap<TKey, TValue, TKeyCodec, TValueCodec>
    where TKey : notnull where TKeyCodec : IScriptElement<TKey> where TValueCodec : IScriptElement<TValue>
{
    private readonly LiveCollection _field;

    internal LiveMap(LiveCollection field)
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
    private readonly LiveCollection _field;

    internal LiveSet(LiveCollection field)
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
    private readonly LiveCollection _field;

    internal LiveArray(LiveCollection field)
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

internal readonly struct LiveCollection(ScriptAccess access, string name, CancellationToken lifetime)
{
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
        TKeyCodec.Write(request.Writer, key);
        return request.TryRead<TValue, TValueCodec>(ElementOp.Get, out value);
    }

    internal bool Apply<T, TCodec>(ElementOp op, T item) where TCodec : IScriptElement<T>
    {
        using var request = Begin();
        TCodec.Write(request.Writer, item);
        return request.Apply(op);
    }

    internal bool Apply<TKey, TValue, TKeyCodec, TValueCodec>(ElementOp op, TKey key, TValue value)
        where TKeyCodec : IScriptElement<TKey> where TValueCodec : IScriptElement<TValue>
    {
        using var request = Begin();
        TKeyCodec.Write(request.Writer, key);
        TValueCodec.Write(request.Writer, value);
        return request.Apply(op);
    }

    private ScriptStructWriter.ElementRequest Begin()
    {
        ObjectDisposedException.ThrowIf(access == null || lifetime.IsCancellationRequested, typeof(LiveCollection));
        return new ScriptStructWriter.ElementRequest(access, name, lifetime);
    }
}

public sealed partial class ScriptStructWriter
{
    // Kind 15 exchanges one bounded packet in place. The native reply overwrites the request prefix.
    internal readonly ref struct ElementRequest
    {
        private const int HeaderSize = 2 * sizeof(int);
        private readonly ScriptAccess _access;
        private readonly string _name;
        private readonly CancellationToken _lifetime;
        internal ScriptStructWriter Writer { get; }

        internal ElementRequest(ScriptAccess access, string name, CancellationToken lifetime)
        {
            _access = access;
            _name = name;
            _lifetime = lifetime;
            Writer = new ScriptStructWriter(access);
            Writer.Reserve(HeaderSize);
        }

        private unsafe int Send(ElementOp op)
        {
            ObjectDisposedException.ThrowIf(_lifetime.IsCancellationRequested, typeof(LiveCollection));
            var buffer = Writer._buffer;
            BinaryPrimitives.WriteInt32LittleEndian(buffer, (int)op);
            BinaryPrimitives.WriteInt32LittleEndian(buffer.AsSpan(sizeof(int)), Writer._length - HeaderSize);
            int result;
            fixed (byte* data = buffer)
            {
                result = _access.Transfer(_name, ScriptValueKind.Element, data, ActorBehavior.MaxPropertyElements, op >= ElementOp.Add);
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
