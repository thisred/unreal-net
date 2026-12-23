namespace Orbit.Bindings;

public abstract unsafe class WidgetHandle
{
    private static nint[] _table = [];
    private static uint _mount;
    private static int _gameThread;
    private readonly ulong _key;
    internal static ActorWorld? World { get; private set; }

    internal WidgetHandle(ulong key)
    {
        _key = key;
    }

    internal static void Connect(uint mount, ulong schema, nint* functions, int count)
    {
        int widgetCount = OrbitPanel.FunctionCount;
        if (World != null || _table.Length != 0 || count <= 0 || mount == 0 || schema != OrbitPanel.Schema || functions == null ||
            (count != widgetCount && count != widgetCount + ActorWorld.FunctionCount))
        {
            throw new InvalidOperationException("Native API mismatch. Rebuild the player and bindings together.");
        }
        var table = new ReadOnlySpan<nint>(functions, count);
        if (table.Contains(0))
        {
            throw new InvalidOperationException("Native function missing.");
        }
        _table = table[..widgetCount].ToArray();
        World = count == widgetCount ? null : new ActorWorld(mount, table[widgetCount..]);
        _gameThread = Environment.CurrentManagedThreadId;
    }

    internal static void SelectPanel(uint panel)
    {
        _mount = panel;
    }

    internal static void Disconnect()
    {
        World?.Disconnect();
        World = null;
        _mount = 0;
        _table = [];
    }

    private nint Resolve(int index)
    {
        if (Environment.CurrentManagedThreadId != _gameThread)
        {
            throw new InvalidOperationException("Access UMG on the game thread.");
        }
        if (_mount == 0 || _key >> 32 != _mount)
        {
            throw new ObjectDisposedException(GetType().Name);
        }
        return _table[index];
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
        var call = (delegate* unmanaged[Cdecl]<ulong, char*, int, int>)Resolve(index);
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
        var call = (delegate* unmanaged[Cdecl]<ulong, float*, int>)Resolve(index);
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
        var call = (delegate* unmanaged[Cdecl]<ulong, byte*, int>)Resolve(index);
        byte value;
        Check(call(_key, &value));
        return value != 0;
    }
}
