using System.Buffers.Binary;
using System.Runtime.CompilerServices;

namespace Orbit.Bindings;

public abstract partial class ActorBehavior
{
    protected T ReadContainer<T, TCodec>(string name) where T : class where TCodec : IScriptElement<T>
    {
        return new ScriptValue(Native, name).ReadContainer<T, TCodec>();
    }

    protected void WriteContainer<T, TCodec>(string name, T value) where T : class where TCodec : IScriptElement<T>
    {
        new ScriptValue(Native, name).WriteContainer<T, TCodec>(value);
    }
}

public readonly partial struct ScriptValue
{
    public T ReadContainer<T, TCodec>() where T : class where TCodec : IScriptElement<T>
        => ReadElementPacket<T, TCodec>(ScriptValueKind.Container);

    private T ReadElementPacket<T, TCodec>(ScriptValueKind kind) where TCodec : IScriptElement<T>
    {
        return ReadPacket(kind, static (bytes, access) =>
        {
            var reader = new ScriptStructReader(bytes, access);
            var result = TCodec.Read(ref reader);
            reader.EnsureComplete();
            return result;
        });
    }

    public void WriteContainer<T, TCodec>(T value) where T : class where TCodec : IScriptElement<T>
    {
        ArgumentNullException.ThrowIfNull(value);
        WritePacket(ScriptValueKind.Container, value, static (writer, items) => writer.WriteElement<T, TCodec>(items));
    }
}

public ref partial struct ScriptStructReader
{
    public T ReadContainer<T, TCodec>() where T : class where TCodec : IScriptElement<T>
    {
        Take(ScriptValueKind.Container, 0);
        return TCodec.Read(ref this);
    }

}

public sealed partial class ScriptStructWriter
{
    public void WriteContainer<T, TCodec>(T? value) where T : class where TCodec : IScriptElement<T>
    {
        Append(ScriptValueKind.Container, 0);
        if (value == null)
        {
            WriteContainerCount(0);
            return;
        }
        WriteElement<T, TCodec>(value);
    }

    internal void WriteElement<T, TCodec>(T value) where TCodec : IScriptElement<T>
    {
        if (!TCodec.SupportsWriterReuse)
        {
            DisableReuse();
        }
        TCodec.Write(this, value);
    }

    internal void WriteContainerCount(int count)
    {
        BinaryPrimitives.WriteInt32LittleEndian(Reserve(sizeof(int)), count);
    }
}

/// <summary>Typed codecs selected by generated call sites. Elements carry their own struct member tags.</summary>
public interface IScriptElement<T>
{
    /// <summary>Opt in only when Write never retains or shares the writer, including on failure.</summary>
    static virtual bool SupportsWriterReuse { get { return false; } }

    static abstract T Read(ref ScriptStructReader reader);
    static abstract void Write(ScriptStructWriter writer, T value);
}

public static class ScriptContainers
{
    // UE's FGenericPlatformStricmp and FString hash fold ASCII letters only.
    internal sealed class FStringComparer : IEqualityComparer<string>
    {
        internal static readonly FStringComparer Instance = new();

        private static char Fold(char value)
        {
            return value is >= 'A' and <= 'Z' ? (char)(value + ('a' - 'A')) : value;
        }

        public bool Equals(string? x, string? y)
        {
            if (ReferenceEquals(x, y))
            {
                return true;
            }
            if (x == null || y == null || x.Length != y.Length)
            {
                return false;
            }
            for (int i = 0; i < x.Length; i++)
            {
                if (Fold(x[i]) != Fold(y[i]))
                {
                    return false;
                }
            }
            return true;
        }

        public int GetHashCode(string value)
        {
            var hash = new HashCode();
            foreach (char c in value)
            {
                hash.Add(Fold(c));
            }
            return hash.ToHashCode();
        }
    }

    private sealed class ActorIdentity : IEqualityComparer<AActor?>
    {
        internal static readonly ActorIdentity Instance = new();

        public bool Equals(AActor? x, AActor? y)
        {
            return ReferenceEquals(x, y) || x != null && y != null && x.Id == y.Id && ReferenceEquals(x.World, y.World);
        }

        public int GetHashCode(AActor? obj)
        {
            return obj?.Id.GetHashCode() ?? 0;
        }
    }

    private static bool IsScriptReference<T>() =>
        typeof(T).IsSubclassOf(typeof(AActor)) || typeof(T).IsSubclassOf(typeof(UActorComponent));

    private static IEqualityComparer<T> Comparer<T>()
    {
        if (typeof(T) == typeof(string))
        {
            return (IEqualityComparer<T>)(object)FStringComparer.Instance;
        }
        if (typeof(T) == typeof(AActor))
        {
            return (IEqualityComparer<T>)(object)ActorIdentity.Instance;
        }
        // A managed class has one current instance per key, regardless of user-defined Equals.
        if (typeof(T).IsAssignableTo(typeof(UObject)) || IsScriptReference<T>())
        {
            return (IEqualityComparer<T>)(object)ReferenceEqualityComparer.Instance;
        }
        return EqualityComparer<T>.Default;
    }

    public readonly struct Map<TKey, TValue, TKeyCodec, TValueCodec> : IScriptElement<Dictionary<TKey, TValue>>
        where TKey : notnull where TKeyCodec : IScriptElement<TKey> where TValueCodec : IScriptElement<TValue>
    {
        public static bool SupportsWriterReuse { get { return true; } }

        public static Dictionary<TKey, TValue> Read(ref ScriptStructReader reader)
        {
            int count = reader.ReadCount(5);
            // A malformed count must not force a large allocation for a user-defined value type.
            int capacity = Math.Min(count, 512 * 1024 / (Unsafe.SizeOf<TKey>() + Unsafe.SizeOf<TValue>()));
            var result = new Dictionary<TKey, TValue>(capacity, Comparer<TKey>());
            for (int i = 0; i < count; i++)
            {
                if (!result.TryAdd(TKeyCodec.Read(ref reader), TValueCodec.Read(ref reader)))
                {
                    throw new InvalidDataException("Duplicate UE map key.");
                }
            }
            return result;
        }

        public static void Write(ScriptStructWriter writer, Dictionary<TKey, TValue> value)
        {
            writer.WriteContainerCount(value.Count);
            var comparer = Comparer<TKey>();
            var keys = ReferenceEquals(value.Comparer, comparer) ? null : new HashSet<TKey>(comparer);
            foreach (var entry in value)
            {
                if (keys != null && !keys.Add(entry.Key))
                {
                    throw new ArgumentException("Duplicate UE map key.", nameof(value));
                }
                writer.WriteElement<TKey, TKeyCodec>(entry.Key);
                writer.WriteElement<TValue, TValueCodec>(entry.Value);
            }
        }
    }

    public readonly struct Set<T, TCodec> : IScriptElement<HashSet<T>> where TCodec : IScriptElement<T>
    {
        public static bool SupportsWriterReuse { get { return true; } }

        public static HashSet<T> Read(ref ScriptStructReader reader)
        {
            int count = reader.ReadCount(2);
            var result = new HashSet<T>(count, Comparer<T>());
            for (int i = 0; i < count; i++)
            {
                var item = TCodec.Read(ref reader);
                // Multiple actors or components can lack a bound script before BeginPlay or after EndPlay.
                if (!result.Add(item) && !(item is null && IsScriptReference<T>()))
                {
                    throw new InvalidDataException("Duplicate UE set element.");
                }
            }
            return result;
        }

        public static void Write(ScriptStructWriter writer, HashSet<T> value)
        {
            writer.WriteContainerCount(value.Count);
            var comparer = Comparer<T>();
            var seen = ReferenceEquals(value.Comparer, comparer) ? null : new HashSet<T>(comparer);
            foreach (var item in value)
            {
                if (seen != null && !seen.Add(item))
                {
                    throw new ArgumentException("Duplicate UE set element.", nameof(value));
                }
                writer.WriteElement<T, TCodec>(item);
            }
        }
    }

    public readonly struct References<T, TCodec> : IScriptElement<T[]> where TCodec : IScriptElement<T>
    {
        public static bool SupportsWriterReuse { get { return true; } }

        public static T[] Read(ref ScriptStructReader reader)
        {
            // Empty names need only two tags and a length. Text has two strings.
            int minimum = typeof(T) == typeof(FName) ? 6 : typeof(T) == typeof(FText) ? 11 : 1 + sizeof(ulong);
            var result = new T[reader.ReadCount(minimum)];
            for (int i = 0; i < result.Length; i++)
            {
                result[i] = TCodec.Read(ref reader);
            }
            return result;
        }

        public static void Write(ScriptStructWriter writer, T[] value)
        {
            writer.WriteContainerCount(value.Length);
            foreach (var item in value)
            {
                writer.WriteElement<T, TCodec>(item);
            }
        }
    }

    public readonly struct Integer : IScriptElement<int>
    {
        public static bool SupportsWriterReuse { get { return true; } }

        public static int Read(ref ScriptStructReader reader)
        {
            return reader.ReadInt32();
        }

        public static void Write(ScriptStructWriter writer, int value)
        {
            writer.WriteInt32(value);
        }
    }

    public readonly struct Text : IScriptElement<string>
    {
        public static bool SupportsWriterReuse { get { return true; } }

        public static string Read(ref ScriptStructReader reader)
        {
            return reader.ReadString();
        }

        public static void Write(ScriptStructWriter writer, string value)
        {
            ArgumentNullException.ThrowIfNull(value);
            writer.WriteString(value);
        }
    }

    public readonly struct Enumeration<T> : IScriptElement<T> where T : struct, Enum
    {
        public static bool SupportsWriterReuse { get { return true; } }

        public static T Read(ref ScriptStructReader reader)
        {
            return reader.ReadEnum<T>();
        }

        public static void Write(ScriptStructWriter writer, T value)
        {
            writer.WriteEnum(value);
        }
    }

    public readonly struct ObjectReference : IScriptElement<UObject?>
    {
        public static bool SupportsWriterReuse { get { return true; } }

        public static UObject? Read(ref ScriptStructReader reader)
        {
            return reader.ReadObjectReference();
        }

        public static void Write(ScriptStructWriter writer, UObject? value)
        {
            writer.WriteObjectReference(value);
        }
    }

    public readonly struct ObjectReference<T> : IScriptElement<T?> where T : UObject
    {
        public static bool SupportsWriterReuse { get { return true; } }

        public static T? Read(ref ScriptStructReader reader)
        {
            return (T?)reader.ReadObjectReference();
        }

        public static void Write(ScriptStructWriter writer, T? value)
        {
            writer.WriteObjectReference(value);
        }
    }

    public readonly struct ActorReference : IScriptElement<AActor?>
    {
        public static bool SupportsWriterReuse { get { return true; } }

        public static AActor? Read(ref ScriptStructReader reader)
        {
            return reader.ReadActorReference();
        }

        public static void Write(ScriptStructWriter writer, AActor? value)
        {
            writer.WriteActorReference(value);
        }
    }

    public readonly struct ActorReference<T> : IScriptElement<T?> where T : AActor
    {
        public static bool SupportsWriterReuse { get { return true; } }

        public static T? Read(ref ScriptStructReader reader)
        {
            return reader.ReadActorReference<T>();
        }

        public static void Write(ScriptStructWriter writer, T? value)
        {
            writer.WriteActorReference<T>(value);
        }
    }

    public readonly struct ComponentReference<T> : IScriptElement<T?> where T : UActorComponent
    {
        public static bool SupportsWriterReuse { get { return true; } }

        public static T? Read(ref ScriptStructReader reader)
        {
            return reader.ReadComponentReference<T>();
        }

        public static void Write(ScriptStructWriter writer, T? value)
        {
            writer.WriteComponentReference<T>(value);
        }
    }

    public readonly struct Structure<T, TCodec> : IScriptElement<T> where T : struct where TCodec : IScriptStructCodec<T>
    {
        public static bool SupportsWriterReuse { get { return true; } }

        public static T Read(ref ScriptStructReader reader)
        {
            return reader.ReadStruct<T, TCodec>();
        }

        public static void Write(ScriptStructWriter writer, T value)
        {
            writer.WriteStruct<T, TCodec>(value);
        }
    }
}
