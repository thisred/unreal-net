using static System.Buffers.Binary.BinaryPrimitives;

namespace Orbit.Bindings;

/// <summary>Built-in struct bodies for generated bindings. The wire order is independent of UE's memory layout.</summary>
public static class ScriptMath
{
    public readonly struct Rotator : IScriptStructCodec<FRotator>
    {
        public static bool SupportsWriterReuse => true;

        public static FRotator Read(ref ScriptStructReader reader)
        {
            var bytes = reader.Take(ScriptValueKind.Rotator, 3 * sizeof(double));
            var value = new FRotator(ReadDoubleLittleEndian(bytes), ReadDoubleLittleEndian(bytes[8..]),
                ReadDoubleLittleEndian(bytes[16..]));
            value.Validate();
            return value;
        }

        public static void Write(ScriptStructWriter writer, FRotator value)
        {
            value.Validate();
            var bytes = writer.Append(ScriptValueKind.Rotator, 3 * sizeof(double));
            WriteDoubleLittleEndian(bytes, value.Pitch);
            WriteDoubleLittleEndian(bytes[8..], value.Yaw);
            WriteDoubleLittleEndian(bytes[16..], value.Roll);
        }
    }

    public readonly struct Transform : IScriptStructCodec<FTransform>
    {
        public static bool SupportsWriterReuse => true;

        public static FTransform Read(ref ScriptStructReader reader)
        {
            var bytes = reader.Take(ScriptValueKind.Transform, 10 * sizeof(double));
            var value = new FTransform(
                new(ReadDoubleLittleEndian(bytes), ReadDoubleLittleEndian(bytes[8..]), ReadDoubleLittleEndian(bytes[16..])),
                new(ReadDoubleLittleEndian(bytes[24..]), ReadDoubleLittleEndian(bytes[32..]),
                    ReadDoubleLittleEndian(bytes[40..]), ReadDoubleLittleEndian(bytes[48..])),
                new(ReadDoubleLittleEndian(bytes[56..]), ReadDoubleLittleEndian(bytes[64..]), ReadDoubleLittleEndian(bytes[72..])));
            value.Validate();
            return value;
        }

        public static void Write(ScriptStructWriter writer, FTransform value)
        {
            value.Validate();
            var bytes = writer.Append(ScriptValueKind.Transform, 10 * sizeof(double));
            WriteDoubleLittleEndian(bytes, value.Translation.X);
            WriteDoubleLittleEndian(bytes[8..], value.Translation.Y);
            WriteDoubleLittleEndian(bytes[16..], value.Translation.Z);
            WriteDoubleLittleEndian(bytes[24..], value.Rotation.X);
            WriteDoubleLittleEndian(bytes[32..], value.Rotation.Y);
            WriteDoubleLittleEndian(bytes[40..], value.Rotation.Z);
            WriteDoubleLittleEndian(bytes[48..], value.Rotation.W);
            WriteDoubleLittleEndian(bytes[56..], value.Scale3D.X);
            WriteDoubleLittleEndian(bytes[64..], value.Scale3D.Y);
            WriteDoubleLittleEndian(bytes[72..], value.Scale3D.Z);
        }
    }

    public readonly struct LinearColor : IScriptStructCodec<FLinearColor>
    {
        public static bool SupportsWriterReuse => true;

        public static FLinearColor Read(ref ScriptStructReader reader)
        {
            var bytes = reader.Take(ScriptValueKind.LinearColor, 4 * sizeof(float));
            var value = new FLinearColor(ReadSingleLittleEndian(bytes), ReadSingleLittleEndian(bytes[4..]),
                ReadSingleLittleEndian(bytes[8..]), ReadSingleLittleEndian(bytes[12..]));
            value.Validate();
            return value;
        }

        public static void Write(ScriptStructWriter writer, FLinearColor value)
        {
            value.Validate();
            var bytes = writer.Append(ScriptValueKind.LinearColor, 4 * sizeof(float));
            WriteSingleLittleEndian(bytes, value.R);
            WriteSingleLittleEndian(bytes[4..], value.G);
            WriteSingleLittleEndian(bytes[8..], value.B);
            WriteSingleLittleEndian(bytes[12..], value.A);
        }
    }
}
