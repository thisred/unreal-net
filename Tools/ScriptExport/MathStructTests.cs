#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyMathStructs()
    {
        Type[] scripts = [typeof(AMathProbe)];
        var editor = new EditorSchema();
        string header = Program.Generate(scripts, editor, report: false);
        foreach (string expected in new[]
        {
            "FRotator Facing = FRotator::ZeroRotator;", "FTransform Pose = FTransform::Identity;",
            "FLinearColor Tint = FLinearColor::Transparent;", "TArray<FTransform> Path;",
            "FLinearColor Shade = FLinearColor::Transparent;", "TMap<FString,FRotator> Rotations;",
            "FOrbitScriptBuffer::Transfer(this->Pose, Kind, Data, Count, bWrite)",
            "FOrbitScriptBuffer::Transfer(this->Path, Kind, Data, Count, bWrite)",
            "FTransform Place(FRotator Angles, UPARAM(ref) FLinearColor& Color, TArray<FTransform>& History)",
            "orbitFrame.Put(0, Angles)", "orbitFrame.Get(1, orbitOut1)", "orbitFrame.Get(2, orbitOut2)",
            "FTransform orbitResult = FTransform::Identity;", "FLinearColor orbitOut1 = FLinearColor::Transparent;",
            "const TArray<FRotator>& Samples", "TMap<int32,FLinearColor> Palette;"
        })
            if (!header.Contains(expected))
                throw new InvalidDataException($"Missing native math declaration or transfer: {expected}");
        using var document = JsonDocument.Parse(editor.Serialize(scripts));
        var actor = document.RootElement.GetProperty("actors")[0];
        var structs = actor.GetProperty("structs");
        var fields = actor.GetProperty("fields").EnumerateArray().ToDictionary(
            f => f.GetProperty("name").GetString()!, f => f.GetProperty("kind").GetString());
        if (structs.GetArrayLength() != 1 || structs[0].GetProperty("name").GetString() != nameof(FMathSample) ||
            fields["Path"] != "TArray<FTransform>" || fields["Facing"] != "FRotator" ||
            fields["Pose"] != "FTransform" || fields["Tint"] != "FLinearColor" || fields["Palette"] != "TMap<int32,FLinearColor>")
            throw new InvalidDataException("Built-in math structures must not introduce generated UStruct dependencies.");
        Reject("Unsupported Blueprint argument", typeof(AMathSet));
        Reject("Unsupported Blueprint argument", typeof(AMathKey));
        Reject("Unsupported replicated property", typeof(AMathReplication));
        Reject("non-null struct array", typeof(ANullableMathArray));
        VerifyMathPackets();
        Console.WriteLine("PASS  native math structs, defaults, frame pins, nested packets, arrays, maps and invalid values.");
    }

    private static void VerifyMathPackets()
    {
        var facing = new FRotator(31.5, -72, 109);
        var pose = new FTransform(new(1, 2, 3), new(.5, -.5, .5, -.5), new(-4, 5, 6));
        var tint = new FLinearColor(1.5f, -.25f, .5f, .75f);

        var writer = new ScriptStructWriter();
        ScriptMath.Rotator.Write(writer, facing);
        ScriptMath.Transform.Write(writer, pose);
        ScriptMath.LinearColor.Write(writer, tint);
        using var bytes = new MemoryStream();
        using var expected = new BinaryWriter(bytes);
        expected.Write((byte)18);
        foreach (double n in new[] { 31.5, -72, 109 }) expected.Write(n);
        expected.Write((byte)19);
        foreach (double n in new[] { 1, 2, 3, .5, -.5, .5, -.5, -4, 5, 6 }) expected.Write(n);
        expected.Write((byte)20);
        foreach (float n in new[] { 1.5f, -.25f, .5f, .75f }) expected.Write(n);
        if (!writer.Bytes.SequenceEqual(bytes.ToArray()))
            throw new InvalidDataException("Unexpected little-endian math packet order.");
        var reader = new ScriptStructReader(writer.Bytes, null!);
        if (ScriptMath.Rotator.Read(ref reader) != facing || ScriptMath.Transform.Read(ref reader) != pose ||
            ScriptMath.LinearColor.Read(ref reader) != tint)
            throw new InvalidDataException("Unexpected math packet round trip.");
        reader.EnsureComplete();

        writer = new ScriptStructWriter();
        writer.WriteStruct<FTransform, ScriptMath.Transform>(pose);
        writer.WriteStructArray<FRotator, ScriptMath.Rotator>([facing, default]);
        ScriptContainers.Map<int, FLinearColor, ScriptContainers.Integer,
            ScriptContainers.Structure<FLinearColor, ScriptMath.LinearColor>>.Write(writer, new() { [1] = tint });
        if (writer.Bytes[0] != 10 || writer.Bytes[1] != 19 || writer.Bytes[82] != 11 ||
            BinaryPrimitives.ReadInt32LittleEndian(writer.Bytes[83..]) != 2 ||
            BinaryPrimitives.ReadInt32LittleEndian(writer.Bytes[87..]) != 25 || writer.Bytes[91] != 18 ||
            writer.Bytes[^18] != 10 || writer.Bytes[^17] != 20)
            throw new InvalidDataException("Unexpected math tags or array element lengths.");
        reader = new ScriptStructReader(writer.Bytes, null!);
        if (reader.ReadStruct<FTransform, ScriptMath.Transform>() != pose ||
            !reader.ReadStructArray<FRotator, ScriptMath.Rotator>().SequenceEqual([facing, default]) ||
            ScriptContainers.Map<int, FLinearColor, ScriptContainers.Integer,
                ScriptContainers.Structure<FLinearColor, ScriptMath.LinearColor>>.Read(ref reader)[1] != tint)
            throw new InvalidDataException("Unexpected nested math packet round trip.");
        reader.EnsureComplete();

        static void Invalid(Action action)
        {
            try { action(); }
            catch (Exception ex) when (ex is InvalidDataException or ArgumentOutOfRangeException) { return; }
            throw new InvalidDataException("Accepted an invalid native math value.");
        }
        Invalid(() => ScriptMath.Transform.Write(new(), default));
        Invalid(() => ScriptMath.Rotator.Write(new(), new(double.NaN, 0, 0)));
        Invalid(() => ScriptMath.LinearColor.Write(new(), new(float.PositiveInfinity, 1, 0)));
        byte[] invalid = new byte[81];
        invalid[0] = 19;
        Invalid(() => ScriptStructReader.Decode<FTransform, ScriptMath.Transform>(invalid, null!));
        Invalid(() => ScriptStructReader.Decode<FTransform, ScriptMath.Transform>(invalid.AsSpan(0, 80), null!));
        invalid[0] = 20;
        BinaryPrimitives.WriteSingleLittleEndian(invalid.AsSpan(1), float.NaN);
        Invalid(() => ScriptStructReader.Decode<FLinearColor, ScriptMath.LinearColor>(invalid.AsSpan(0, 17), null!));
    }
}

[UStruct]
public struct FMathSample
{
    [UProperty] public FLinearColor Shade { get; set; }
    [UProperty] public FTransform[] Poses { get; set; }
    [UProperty] public Dictionary<string, FRotator> Rotations { get; set; }
}

[UClass]
public sealed class AMathProbe : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FRotator Facing { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FTransform Pose { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FLinearColor Tint { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FTransform[] Path { get; set; } = [];
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public Dictionary<int, FLinearColor> Palette { get; set; } = [];
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FMathSample Sample { get; set; }
    [UFunction] public FTransform Place(FRotator angles, ref FLinearColor color, out FTransform[] history)
    {
        history = Path;
        return Pose;
    }
    [UFunction] public FRotator Orient(FRotator[] samples) => samples[0];
}

[UClass] public sealed class AMathSet : AActor
{
    [UFunction] public HashSet<FLinearColor> Colors() => [];
}
[UClass] public sealed class AMathKey : AActor
{
    [UFunction] public Dictionary<FTransform, int> Poses() => [];
}
[UClass] public sealed class AMathReplication : AActor
{
    [GeneratedBinding, UProperty(Replicated = true)] public FRotator Facing { get; set; }
}
[UClass] public sealed class ANullableMathArray : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FTransform[]? Poses { get; set; }
}
#endif
