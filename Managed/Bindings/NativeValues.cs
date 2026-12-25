using System.Buffers.Binary;
using System.Runtime.CompilerServices;

namespace Orbit.Bindings;

public readonly partial struct ScriptValue
{
    public T ReadNativePacket<T, TCodec>() where TCodec : IScriptElement<T> =>
        ReadElementPacket<T, TCodec>(ScriptValueKind.Struct);

    public void WriteNativePacket<T, TCodec>(T value) where TCodec : IScriptElement<T> =>
        WritePacket(ScriptValueKind.Struct, value, static (writer, item) => writer.NativeField<T, TCodec>(item));
}

public ref partial struct ScriptStructReader
{
    internal void BeginNativeRecord() => Take(ScriptValueKind.Struct, 0);
    internal T? NativeComponent<T>() where T : UActorComponent
    {
        ulong key = BinaryPrimitives.ReadUInt64LittleEndian(Take(ScriptValueKind.NativeComponent, 8));
        return key == 0 ? null : _access.World.GetComponentProxy<T>(key);
    }

    internal T NativeField<T, TCodec>() where TCodec : IScriptElement<T> => TCodec.Read(ref this);
}

public sealed partial class ScriptStructWriter
{
    internal void BeginNativeRecord() => Append(ScriptValueKind.Struct, 0);

    internal void NativeComponent(UActorComponent? value)
    {
        var access = _access ?? throw new InvalidOperationException("A component requires a bound UE world.");
        BinaryPrimitives.WriteUInt64LittleEndian(Append(ScriptValueKind.NativeComponent, 8), value?.GetNativeKey(access.World) ?? 0);
    }

    internal void NativeField<T, TCodec>(T value) where TCodec : IScriptElement<T>
    {
        // Default-initialized records contain null collections. UE stores empty collections.
        if (value is null && (typeof(T).IsArray || typeof(T).IsGenericType)) WriteContainerCount(0);
        else WriteElement<T, TCodec>(value);
    }
}

// Element tags describe values inside an opaque Struct packet. The reflected call also
// checks the full native type path (including collection arguments) before dispatch.
public static class NativeValues
{
    public readonly struct Actor<T> : IScriptElement<T?> where T : BlueprintProxy, INativeView<T, AActor>
    {
        public static bool SupportsWriterReuse => true;
        public static T? Read(ref ScriptStructReader reader) =>
            reader.ReadActorReference() is { } value ? T.Wrap(value) : null;
        public static void Write(ScriptStructWriter writer, T? value) =>
            writer.WriteActorReference((AActor?)value?.Target);
    }

    public readonly struct Object<T> : IScriptElement<T?> where T : BlueprintProxy, INativeView<T, UObject>
    {
        public static bool SupportsWriterReuse => true;
        public static T? Read(ref ScriptStructReader reader) =>
            reader.ReadObjectReference() is { } value ? T.Wrap(value) : null;
        public static void Write(ScriptStructWriter writer, T? value) =>
            writer.WriteObjectReference((UObject?)value?.Target);
    }

    public readonly struct Component<T> : IScriptElement<T?> where T : UActorComponent
    {
        public static bool SupportsWriterReuse => true;
        public static T? Read(ref ScriptStructReader reader) => reader.NativeComponent<T>();
        public static void Write(ScriptStructWriter writer, T? value) => writer.NativeComponent(value);
    }

    public readonly struct Vector2 : IScriptElement<FVector2D>
    {
        public static bool SupportsWriterReuse => true;
        public static FVector2D Read(ref ScriptStructReader reader)
        {
            reader.BeginNativeRecord();
            return new(Real.Read(ref reader), Real.Read(ref reader));
        }
        public static void Write(ScriptStructWriter writer, FVector2D value)
        {
            writer.BeginNativeRecord();
            Real.Write(writer, value.X);
            Real.Write(writer, value.Y);
        }
    }

    public readonly struct Vector4 : IScriptElement<FVector4>
    {
        public static bool SupportsWriterReuse => true;
        public static FVector4 Read(ref ScriptStructReader reader)
        {
            reader.BeginNativeRecord();
            return new(Real.Read(ref reader), Real.Read(ref reader), Real.Read(ref reader), Real.Read(ref reader));
        }
        public static void Write(ScriptStructWriter writer, FVector4 value)
        {
            writer.BeginNativeRecord();
            Real.Write(writer, value.X);
            Real.Write(writer, value.Y);
            Real.Write(writer, value.Z);
            Real.Write(writer, value.W);
        }
    }

    // Standalone FQuat values include intermediate, non-unit quaternion results.
    public readonly struct Quaternion : IScriptElement<FQuat>
    {
        public static bool SupportsWriterReuse => true;
        public static FQuat Read(ref ScriptStructReader reader)
        {
            var v = Vector4.Read(ref reader);
            return new(v.X, v.Y, v.Z, v.W);
        }
        public static void Write(ScriptStructWriter writer, FQuat value) =>
            Vector4.Write(writer, new(value.X, value.Y, value.Z, value.W));
    }

    public readonly struct Real : IScriptElement<double>
    {
        public static bool SupportsWriterReuse => true;
        public static double Read(ref ScriptStructReader reader)
        {
            double value = BinaryPrimitives.ReadDoubleLittleEndian(reader.Take(ScriptValueKind.Double, 8));
            return double.IsFinite(value) ? value : throw new InvalidDataException("Invalid UE double.");
        }
        public static void Write(ScriptStructWriter writer, double value)
        {
            if (!double.IsFinite(value)) throw new ArgumentOutOfRangeException(nameof(value));
            BinaryPrimitives.WriteDoubleLittleEndian(writer.Append(ScriptValueKind.Double, 8), value);
        }
    }

    public readonly struct Integer64 : IScriptElement<long>
    {
        public static bool SupportsWriterReuse => true;
        public static long Read(ref ScriptStructReader reader) =>
            BinaryPrimitives.ReadInt64LittleEndian(reader.Take(ScriptValueKind.Int64, 8));
        public static void Write(ScriptStructWriter writer, long value) =>
            BinaryPrimitives.WriteInt64LittleEndian(writer.Append(ScriptValueKind.Int64, 8), value);
    }

    public readonly struct Byte : IScriptElement<byte>
    {
        public static bool SupportsWriterReuse => true;
        public static byte Read(ref ScriptStructReader reader) => reader.Take(ScriptValueKind.Byte, 1)[0];
        public static void Write(ScriptStructWriter writer, byte value) => writer.Append(ScriptValueKind.Byte, 1)[0] = value;
    }

    public readonly struct Enumeration<T> : IScriptElement<T> where T : unmanaged, Enum
    {
        public static bool SupportsWriterReuse => true;
        private static readonly long Mask = typeof(T).IsDefined(typeof(FlagsAttribute), false)
            ? Enum.GetValues<T>().Aggregate(0L, (mask, bit) => mask | Convert.ToInt64(bit)) : -1;

        private static bool Accepts(T value) => Mask == -1 ? Enum.IsDefined(value) :
            (Unsafe.As<T, long>(ref value) & ~Mask) == 0;
        public static T Read(ref ScriptStructReader reader)
        {
            if (Enum.GetUnderlyingType(typeof(T)) != typeof(long)) throw new InvalidDataException("Invalid enum storage.");
            long raw = BinaryPrimitives.ReadInt64LittleEndian(reader.Take(ScriptValueKind.NativeEnum, 8));
            return Unsafe.As<long, T>(ref raw);
        }
        public static void Write(ScriptStructWriter writer, T value)
        {
            if (Enum.GetUnderlyingType(typeof(T)) != typeof(long) || !Accepts(value))
                throw new ArgumentOutOfRangeException(nameof(value));
            BinaryPrimitives.WriteInt64LittleEndian(writer.Append(ScriptValueKind.NativeEnum, 8), Unsafe.As<T, long>(ref value));
        }
    }

    public readonly struct Single : IScriptElement<float>
    {
        public static bool SupportsWriterReuse => true;
        public static float Read(ref ScriptStructReader reader) => reader.ReadSingle();
        public static void Write(ScriptStructWriter writer, float value) => writer.WriteSingle(value);
    }

    public readonly struct Boolean : IScriptElement<bool>
    {
        public static bool SupportsWriterReuse => true;
        public static bool Read(ref ScriptStructReader reader) => reader.ReadBoolean();
        public static void Write(ScriptStructWriter writer, bool value) => writer.WriteBoolean(value);
    }

    public readonly struct Vector : IScriptElement<FVector>
    {
        public static bool SupportsWriterReuse => true;
        public static FVector Read(ref ScriptStructReader reader) => reader.ReadLiveVector();
        public static void Write(ScriptStructWriter writer, FVector value) => writer.WriteLiveVector(value);
    }

    public readonly struct Sequence<T, TCodec> : IScriptElement<T[]> where TCodec : IScriptElement<T>
    {
        public static bool SupportsWriterReuse => true;
        public static T[] Read(ref ScriptStructReader reader)
        {
            int count = reader.ReadCount(2);
            if (count > 512 * 1024 / Unsafe.SizeOf<T>()) throw new InvalidDataException("UE array is too large.");
            var result = new T[count];
            for (int i = 0; i < count; i++) result[i] = TCodec.Read(ref reader);
            return result;
        }
        public static void Write(ScriptStructWriter writer, T[] value)
        {
            writer.WriteContainerCount(value.Length);
            foreach (var element in value) writer.WriteElement<T, TCodec>(element);
        }
    }
}
