namespace Orbit.Bindings;

public abstract unsafe class WidgetHandle
{
    // UE can nest a server or client callback inside another PIE world on the same thread.
    // Keep ownership in the session and expose only a scoped view to legacy panel APIs.
    internal sealed class Connection(nint[] table, ActorWorld? world)
    {
        internal readonly nint[] Table = table;
        internal readonly ActorWorld? World = world;
        internal uint Panel;
    }
    [ThreadStatic] private static Connection? _current;
    [ThreadStatic] private static Dictionary<uint, Connection>? _connections;
    private readonly ulong _key;
    internal static ActorWorld? World => _current?.World;
    internal static ActorWorld? FindWorld(uint mount) => _connections?.GetValueOrDefault(mount)?.World;

    internal readonly ref struct BindingScope
    {
        private readonly Connection? _previous;
        internal BindingScope(uint mount)
        {
            _previous = _current;
            _current = _connections?.GetValueOrDefault(mount);
        }
        public void Dispose() => _current = _previous;
    }

    internal WidgetHandle(ulong key)
    {
        _key = key;
    }

    internal static void Connect(uint mount, ulong schema, nint* functions, int count)
    {
        if (functions == null) throw new InvalidOperationException("Native function table missing.");
        Connect(mount, schema, new ReadOnlySpan<nint>(functions, count));
    }

    internal static void Connect(uint mount, ulong schema, ReadOnlySpan<nint> table)
    {
        int count = table.Length;
        int widgetCount = OrbitPanel.FunctionCount;
        if (_current != null || count <= 0 || mount == 0 || schema != OrbitPanel.Schema ||
            (count != widgetCount && count != widgetCount + ActorWorld.FunctionCount))
        {
            throw new InvalidOperationException("Native API mismatch. Rebuild the player and bindings together.");
        }
        if (table.Contains(0))
        {
            throw new InvalidOperationException("Native function missing.");
        }
        var connection = new Connection(table[..widgetCount].ToArray(),
            count == widgetCount ? null : new ActorWorld(mount, table[widgetCount..]));
        (_connections ??= []).Add(mount, connection);
        _current = connection;
    }

    internal static void SelectPanel(uint panel)
    {
        if (_current == null) throw new InvalidOperationException("No active UMG connection on this thread.");
        _current.Panel = panel;
    }

    internal static void Disconnect(uint mount)
    {
        try { World?.Disconnect(); }
        finally
        {
            _connections?.Remove(mount);
            _current = null;
        }
    }

    private nint Resolve(int index, bool read = false)
    {
        if (_current == null)
        {
            throw new InvalidOperationException("Access UMG on the game thread.");
        }
        if (_current.Panel == 0 || _key >> 32 != _current.Panel)
        {
            throw new ObjectDisposedException(GetType().Name);
        }
        if (!read && _current.World is { RejectWorldWrites: true })
            throw new InvalidOperationException("Cannot update a panel during reload validation or after retirement.");
        return _current.Table[index];
    }

    private static void Check(int result)
    {
        if (result < 0)
        {
            throw new InvalidOperationException("Expired or incorrectly typed UMG widget.");
        }
    }

    internal void WriteText(int index, string value)
    {
        ArgumentNullException.ThrowIfNull(value);
        if (value.AsSpan().Contains('\0'))
        {
            throw new ArgumentException("Embedded nulls are not supported.", nameof(value));
        }
        var call = (delegate* unmanaged[Cdecl]<ulong, char*, int, int>)Resolve(index);
        fixed (char* text = value)
        {
            Check(call(_key, text, value.Length));
        }
    }

    internal string ReadText(int index)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, char*, int, int>)Resolve(index, read: true);
        const int capacity = 256;
        char* shortText = stackalloc char[capacity];
        int length = call(_key, shortText, capacity);
        Check(length);
        if (length <= capacity)
        {
            return new string(shortText, 0, length);
        }

        var full = new char[length];
        fixed (char* buffer = full)
        {
            if (call(_key, buffer, length) != length)
            {
                throw new InvalidOperationException("Text changed while reading.");
            }
        }
        return new string(full);
    }

    internal void WriteColor(int index, uint rgb)
    {
        ArgumentOutOfRangeException.ThrowIfGreaterThan(rgb, 0xFFFFFFu);
        var call = (delegate* unmanaged[Cdecl]<ulong, uint, int>)Resolve(index);
        Check(call(_key, rgb));
    }

    internal void WriteFloat(int index, float value)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, float, int>)Resolve(index);
        Check(call(_key, value));
    }

    internal float ReadFloat(int index)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, float*, int>)Resolve(index, read: true);
        float value;
        Check(call(_key, &value));
        return value;
    }

    internal void WriteBool(int index, bool value)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, byte, int>)Resolve(index);
        Check(call(_key, value ? (byte)1 : (byte)0));
    }

    internal bool ReadBool(int index)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, byte*, int>)Resolve(index, read: true);
        byte value;
        Check(call(_key, &value));
        return value != 0;
    }
}
