#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Runtime.CompilerServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyScenePreview()
    {
        static void Invalid(Action call, [CallerArgumentExpression(nameof(call))] string? expression = null)
        {
            try { call(); }
            catch (ArgumentException) { return; }
            throw new InvalidDataException($"Expected rejection of {expression}.");
        }

        static void Rotation(FRotator angles, FQuat expected)
        {
            var q = angles.Quaternion();
            if (!(Math.Abs(q.X - expected.X) < 1e-12 && Math.Abs(q.Y - expected.Y) < 1e-12 &&
                  Math.Abs(q.Z - expected.Z) < 1e-12 && Math.Abs(q.W - expected.W) < 1e-12))
                throw new InvalidDataException($"Unexpected UE rotation for {angles}: {q}.");
        }

        double h = Math.Sqrt(.5);
        Rotation(default, FQuat.Identity);
        Rotation(new(90, 0, 0), new(0, -h, 0, h));
        Rotation(new(0, 450, 0), new(0, 0, h, h));
        Rotation(new(0, 0, 90), new(-h, 0, 0, h));
        Rotation(new(90, 90, 0), new(.5, -.5, .5, .5));
        Invalid(() => new FRotator(double.NaN, 0, 0).Quaternion());
        Invalid(() => new FRotator(0, double.PositiveInfinity, 0).Quaternion());
        Invalid(() => new FRotator(0, 0, double.NegativeInfinity).Quaternion());

        const string mesh = "/Engine/BasicShapes/Cube.Cube", surface = "/Game/Materials/M.M";
        var preview = new ScenePreview("Group");
        var local = new FTransform(new(10, 20, 30), new(.5, -.5, .5, .5), new(1, 2, 3));
        FLinearColor tint = new(.25f, .5f, .75f, 1);
        Invalid(() => preview.AddPivot(local, parent: -2));
        Invalid(() => preview.AddPivot(local, parent: 0));
        Invalid(() => preview.AddPivot(default));
        Invalid(() => preview.AddPivot(local, tag: new string('x', 1024)));
        Invalid(() => preview.AddMesh(local, mesh, materialIndex: 0));
        Invalid(() => preview.AddMesh(local, "/Game/MissingObjectName"));
        Invalid(() => preview.AddInstances(local, mesh, Enumerable.Repeat(local, 65537).ToArray()));
        Invalid(() => preview.AddMaterial(surface, scalars: Enumerable.Range(0, 257).ToDictionary(i => $"P{i}", i => (float)i)));
        Invalid(() => preview.AddMaterial(surface, scalars: new Dictionary<string, float> { ["Power"] = float.NaN }));
        Invalid(() => preview.AddBoxCollision(local, new(1, -1, 1)));
        Invalid(() => preview.AddText(local, "a\0b", 10, tint));
        Invalid(() => preview.AddPointLight(local, tint, 1, float.PositiveInfinity));

        int material = preview.AddMaterial(surface, new Dictionary<string, FLinearColor> { ["Tint"] = tint },
            new Dictionary<string, float> { ["Power"] = 2 });
        int root = preview.AddPivot(local, tag: "Root");
        preview.AddMesh(local, mesh, material, "BlockAll", hidden: true, parent: root);
        FTransform[] instances = [FTransform.Identity];
        preview.AddInstances(local, mesh, instances, castShadow: true);
        instances[0] = default; // The builder must have taken a snapshot.
        preview.AddBoxCollision(local, new(4, 5, 6), root);
        preview.AddText(local, "灯", 12, tint);
        preview.AddPointLight(local, tint, 3, 100, 5, true);

        string path = Path.GetTempFileName();
        try
        {
            preview.Write(path);
            using var file = new BinaryReader(File.OpenRead(path), Encoding.Unicode);
            // Check the UE wire values directly, including wide-string lengths, byte flags and XYZW order.
            void Expect(params object[] fields)
            {
                foreach (var field in fields)
                {
                    long offset = file.BaseStream.Position;
                    bool matches = field switch
                    {
                        byte b => file.ReadByte() == b,
                        int i => file.ReadInt32() == i,
                        float f => file.ReadSingle() == f,
                        double d => file.ReadDouble() == d,
                        string s => file.ReadInt32() == -(s.Length + 1) && new string(file.ReadChars(s.Length + 1)) == s + '\0',
                        _ => false
                    };
                    if (!matches) throw new InvalidDataException($"Expected {field} at preview offset {offset}.");
                }
            }
            void Node(byte kind, int parent = -1, string tag = "") =>
                Expect(kind, parent, tag, .5, -.5, .5, .5, 10d, 20d, 30d, 1d, 2d, 3d);

            Expect(0x554E5001, "Group", 1, surface, 1, "Tint", .25f, .5f, .75f, 1f, 1, "Power", 2f, 6);
            Node(0, -1, "Root");
            Node(1, 0);
            Expect(mesh, 0, "BlockAll", (byte)1, (byte)0);
            Node(2);
            Expect(mesh, -1, "NoCollision", (byte)0, (byte)1, 1, 0d, 0d, 0d, 1d, 0d, 0d, 0d, 1d, 1d, 1d);
            Node(3, 0);
            Expect(4d, 5d, 6d);
            Node(4);
            Expect("灯", 12f, .25f, .5f, .75f, 1f);
            Node(5);
            Expect(.25f, .5f, .75f, 1f, 3f, 100f, 5f, (byte)1);
            if (file.BaseStream.Position != file.BaseStream.Length)
                throw new InvalidDataException("Unexpected data after the last preview node.");
        }
        finally { File.Delete(path); }
        Console.WriteLine("PASS  scene preview wire format, hierarchy, validation and UE quaternion conventions.");
        VerifyPreviewExport();
    }

    private static void VerifyPreviewExport()
    {
        static void RejectExport(Action call, [CallerArgumentExpression(nameof(call))] string? expression = null)
        {
            try { call(); }
            catch (InvalidDataException) { return; }
            throw new InvalidDataException($"Expected rejection of {expression}.");
        }

        string header = Program.Generate([typeof(APreviewProbe)], report: false);
        if (!header.Contains("#include \"OrbitScenePreview.h\"") ||
            !header.Contains("BuildScenePreview(this, TEXT(\"Beacon\"))") ||
            !header.Contains("ClearScenePreview(this)"))
            throw new InvalidDataException("Generated Actor is missing editor preview construction or cleanup.");
        RejectExport(() => Program.Generate([typeof(ABadPreviewName)], report: false));
        string scaled = Program.Generate([typeof(AScaledPreview)], report: false);
        if (!scaled.Contains("BuildScenePreview(this, TEXT(\"Lights\"), this->Intensity)") ||
            !scaled.Contains("meta = (ClampMin = \"0\", ClampMax = \"3.5\")") ||
            !scaled.Contains("VisibleInstanceOnly, BlueprintReadOnly"))
            throw new InvalidDataException("Missing instance-specific preview lighting or field metadata.");
        RejectExport(() => Program.Generate([typeof(AMissingPreviewScale)], report: false));
        RejectExport(() => Program.Generate([typeof(AInvalidPreviewScale)], report: false));
        RejectExport(() => Program.Generate([typeof(AReservedPreviewFile)], report: false));
        RejectExport(() => Program.Generate([typeof(AReversedLimits)], report: false));
        RejectExport(() => Program.Generate([typeof(AConflictingVisibility)], report: false));

        Type[] classes = [typeof(APreviewProbe), typeof(AScaledPreview), typeof(APreviewBase),
            typeof(APreviewGallery), typeof(APreviewGalleryChild)];
        VerifyDynamicReferences(classes);
        using var document = JsonDocument.Parse(Manifest(classes));
        var layouts = document.RootElement.GetProperty("actors").EnumerateArray()
            .ToDictionary(actor => actor.GetProperty("nativeName").GetString()!);
        var parent = layouts[nameof(APreviewBase)];
        var gallery = layouts[nameof(APreviewGallery)];
        var inherited = layouts[nameof(APreviewGalleryChild)];
        if (parent.TryGetProperty("editorPreview", out _) ||
            layouts[nameof(APreviewProbe)].GetProperty("editorPreview").GetRawText() !=
                """{"name":"Beacon","lightScaleProperty":""}""" ||
            layouts[nameof(AScaledPreview)].GetProperty("editorPreview").GetRawText() !=
                """{"name":"Lights","lightScaleProperty":"Intensity"}""" ||
            gallery.GetProperty("editorPreview").GetRawText() != """{"name":"Studio","lightScaleProperty":"LightScale"}""" ||
            gallery.GetProperty("actorDefaults").GetProperty("rootName").GetString() != "Studio" ||
            inherited.GetProperty("editorPreview").GetRawText() != gallery.GetProperty("editorPreview").GetRawText() ||
            inherited.GetProperty("actorClasses")[0].GetProperty("name").GetString() != "RulesClass" ||
            inherited.GetProperty("fields")[0].GetProperty("kind").GetString() != "float")
            throw new InvalidDataException("A preview must follow its actor hierarchy and retain the declaring float property.");

        string shape = $"orbit-actor-v2/{typeof(APreviewGallery).FullName}|base:{typeof(APreviewBase).FullName}:" +
            parent.GetProperty("schema").GetString() + "|actor-defaults:Studio:Inherit|editor-preview:Studio:LightScale";
        string generated = Program.Generate(classes, report: false);
        if (new ScriptSurface(typeof(APreviewGallery)).Schema !=
                BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape))) ||
            generated.Split("BuildScenePreview(this, TEXT(\"Studio\"), this->LightScale)").Length != 2)
            throw new InvalidDataException("The preview name and scale must enter the schema while the constructor hook is emitted once.");

        var temp = Directory.CreateTempSubdirectory("OrbitPreview-");
        try
        {
            void Export(params Type[] types) => PreviewExport.Write(types, temp.FullName);
            RejectExport(() => Export(typeof(ABadPreviewName)));
            RejectExport(() => Export(typeof(InstancePreview)));
            RejectExport(() => Export(typeof(ParameterizedPreview)));
            RejectExport(() => Export(typeof(NullPreview)));
            RejectExport(() => Export(typeof(APreviewProbe), typeof(PreviewFactory)));

            Export(typeof(PreviewFactory));
            string expected = Path.Combine(temp.FullName, "expected.bin");
            PreviewFactory.Make().Write(expected);
            byte[] actual = File.ReadAllBytes(Path.Combine(temp.FullName, "beacon.preview"));
            if (!actual.SequenceEqual(File.ReadAllBytes(expected)))
                throw new InvalidDataException("The exported file did not match the non-Actor preview factory.");
        }
        finally { temp.Delete(recursive: true); }
        Console.WriteLine("PASS  dynamic inherited previews, light scale, native Actor hooks, standalone factories and unique filenames.");
    }
}

[UClass]
public sealed class APreviewProbe : AActor
{
    [EditorPreview("Beacon")] public static ScenePreview Make() => new();
}

[UClass]
public sealed class AScaledPreview : AActor
{
    [UProperty(1f, ClampMin = 0, ClampMax = 3.5)] public float Intensity { get; set; }
    [UProperty(0, VisibleInstanceOnly = true), GeneratedBinding] public int Count { get; set; }
    [EditorPreview("Lights", LightScaleProperty = nameof(Intensity))] public static ScenePreview Make() => new();
}

[UClass]
public sealed class AMissingPreviewScale : AActor
{
    [EditorPreview("Lights", LightScaleProperty = "Missing")] public static ScenePreview Make() => new();
}

[UClass, ActorDefaults(RootName = "Studio")]
public abstract class APreviewBase : AActor<int>
{
    [GeneratedBinding, UProperty(1f, BlueprintReadWrite = true)] public float LightScale { get; set; }
    [ActorClassProperty] public ActorClass? RulesClass { get; private set; }
}

[UClass]
public class APreviewGallery : APreviewBase
{
    [EditorPreview("Studio", LightScaleProperty = nameof(LightScale))]
    private static ScenePreview Build() => throw new InvalidOperationException("Schema discovery must never invoke preview code.");
}

[UClass] public sealed class APreviewGalleryChild : APreviewGallery { }

[UClass]
public sealed class AInvalidPreviewScale : AActor
{
    [UProperty(1)] public int LightScale { get; set; }
    [EditorPreview("WrongScale", LightScaleProperty = nameof(LightScale))] public static ScenePreview Make() => new();
}

[UClass]
public sealed class AReservedPreviewFile : AActor
{
    [EditorPreview("Com1")] public static ScenePreview Make() => new();
}

[UClass]
public sealed class AReversedLimits : AActor
{
    [UProperty(2, ClampMin = 4, ClampMax = 1)] public int Limits { get; set; }
}

[UClass]
public sealed class AConflictingVisibility : AActor
{
    [UProperty(0, VisibleInstanceOnly = true, BlueprintReadWrite = true), GeneratedBinding]
    public int Value { get; set; }
}

[UClass]
public sealed class ABadPreviewName : AActor
{
    [EditorPreview("Bad\"Name")] public static ScenePreview Make() => new();
}

internal static class PreviewFactory
{
    [EditorPreview("beacon")] public static ScenePreview Make() => new("Factory");
}

internal sealed class InstancePreview
{
    [EditorPreview("Instance")] public ScenePreview Make() => new();
}

internal static class ParameterizedPreview
{
    [EditorPreview("Arguments")] public static ScenePreview Make(int count) => new();
}

internal static class NullPreview
{
    [EditorPreview("Empty")] public static ScenePreview Make() => null!;
}
#endif
