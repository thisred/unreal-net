namespace Orbit.Bindings;

public sealed unsafe partial class ActorWorld
{
    private const int MaxWorldArrayUnits = 65536;

    internal T[] ReadObjectArray<T>(int slot, ulong key, Action<int> check, bool option = false,
        ComponentFilter? filter = null) where T : class
    {
        if (filter is { ManagedName: { } name } managed)
        {
            List<T> matches = [];
            QueryComponentScripts(key, name, managed.Tag, matches);
            return matches.ToArray();
        }
        ReadOnlySpan<ulong> keys = ReadArray<ulong>(slot, key, check, option, stackalloc ulong[64], filter);
        foreach (ulong value in keys)
        {
            if (value >> 32 != _mount || (value & 0x80000000) == 0)
            {
                throw new InvalidOperationException("UE returned an object key outside this world.");
            }
        }
        if (keys.IsEmpty)
        {
            return [];
        }
        var result = new T[keys.Length];
        for (int i = 0; i < keys.Length; i++)
        {
            object proxy = typeof(T) == typeof(AActor)
                ? _actors.Get(this, new ActorId(keys[i]))
                : GetComponentProxy(keys[i]);
            result[i] = (T)proxy;
        }
        return result;
    }

    internal string[] ReadNameArray(int slot, ulong key, Action<int> check, bool option = false)
    {
        ReadOnlySpan<char> text = ReadArray<char>(slot, key, check, option, stackalloc char[256]);
        List<string> names = [];
        while (!text.IsEmpty)
        {
            int length = text[0];
            if (length >= text.Length)
            {
                throw new InvalidOperationException("UE returned a truncated name.");
            }
            names.Add(new string(text.Slice(1, length)));
            text = text[(length + 1)..];
        }
        return names.ToArray();
    }

    // Only the final successful snapshot is published. UE never owns or retains the caller's buffer.
    private ReadOnlySpan<T> ReadArray<T>(int slot, ulong key, Action<int> check, bool option, Span<T> buffer,
        ComponentFilter? filter = null)
        where T : unmanaged
    {
        nint function = Function(slot);
        bool retried = false;
        while (true)
        {
            int count = -1;
            int status;
            fixed (T* data = buffer)
            {
                if (filter is { } query)
                {
                    var call = (delegate* unmanaged[Cdecl]<ulong, ushort, char*, int, void*, int, int*, int>)function;
                    fixed (char* tag = query.Tag)
                    {
                        status = call(key, query.Kind, tag, query.Tag?.Length ?? 0, data, buffer.Length, &count);
                    }
                }
                else
                {
                    var call = (delegate* unmanaged[Cdecl]<ulong, byte, void*, int, int*, int>)function;
                    status = call(key, option ? (byte)1 : (byte)0, data, buffer.Length, &count);
                }
            }
            if (status == 1)
            {
                if (retried || count <= buffer.Length || count > MaxWorldArrayUnits)
                {
                    throw new InvalidOperationException("UE requested an invalid or unstable array length.");
                }
                retried = true;
                buffer = new T[count];
                continue;
            }
            check(status);
            if ((uint)count > (uint)buffer.Length)
            {
                throw new InvalidOperationException("UE returned an invalid array length.");
            }
            return buffer[..count];
        }
    }
}

public unsafe partial class UPrimitiveComponent
{
    private void WritePrimitiveFloats(int slot, int dataIndex, float[] values)
    {
        ArgumentNullException.ThrowIfNull(values);
        ArgumentOutOfRangeException.ThrowIfNegative(dataIndex);
        var call = (delegate* unmanaged[Cdecl]<ulong, int, float*, int, int>)_world.Function(slot);
        fixed (float* data = values)
        {
            int status = call(_key, dataIndex, data, values.Length);
            if (status == -2)
            {
                throw new ArgumentOutOfRangeException(nameof(values),
                    "Expected finite floats within the component's custom primitive data range.");
            }
            Check(status);
        }
    }
}
