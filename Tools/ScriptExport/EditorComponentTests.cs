#if !ORBIT_STANDALONE
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static string Manifest(params Type[] scripts)
    {
        var editor = new EditorSchema();
        string header = Program.Generate(scripts, editor, report: false);
        if (header != Program.Generate(scripts, report: false))
            throw new InvalidDataException("Editor classification changed the shipping header.");
        return editor.Serialize(scripts);
    }

    private static void VerifyEditorComponents()
    {
        string hash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(Program.Generate([], report: false))));
        string schema = new ScriptSurface(typeof(AEditorFields)).Schema.ToString("X16");
        string actor = $$"""{"managedName":"Orbit.ScriptExport.AEditorFields","nativeName":"AEditorFields","schema":"{{schema}}","fields":[{"name":"Points","kind":"int32","defaultValue":"42","live":false}]}""";
        if (Manifest() != $$"""{"staticHash":"{{hash}}","actors":[]}""" ||
            Manifest(typeof(AEditorFields)) != $$"""{"staticHash":"{{hash}}","actors":[{{actor}}]}""")
            throw new InvalidDataException("Projects without dynamic components must retain the previous editor manifest bytes.");

        Type[] types = [typeof(UEditorMeter), typeof(UEditorSocket), typeof(UEditorEmpty), typeof(AEditorFields),
            typeof(FItemStack), typeof(FNestedArray), typeof(EProbeMode)];
        string json = Manifest(types);
        using var manifest = JsonDocument.Parse(json);
        var root = manifest.RootElement;
        var components = root.GetProperty("components");
        if (json != Manifest([.. types.Reverse()]) || root.GetProperty("staticHash").GetString() != hash ||
            root.GetProperty("actors").GetRawText() != $"[{actor}]" || components.GetArrayLength() != 3 ||
            components[0].GetProperty("fields").GetArrayLength() != 0 || components[0].TryGetProperty("functions", out _))
            throw new InvalidDataException("Adding dynamic components must leave the native hash and actor layouts unchanged.");

        Type[] expected = [typeof(UEditorEmpty), typeof(UEditorMeter), typeof(UEditorSocket)];
        for (int i = 0; i < expected.Length; i++)
        {
            var component = components[i];
            var type = expected[i];
            if (component.GetProperty("managedName").GetString() != type.FullName ||
                component.GetProperty("nativeName").GetString() != type.Name ||
                component.GetProperty("kind").GetString() != (type == typeof(UEditorSocket) ? "SceneComponent" : "ActorComponent") ||
                component.GetProperty("schema").GetString() != new ScriptSurface(type).Schema.ToString("X16"))
                throw new InvalidDataException($"Wrong editor component identity, root or schema for {type}.");
        }

        var meter = components[1];
        var fields = meter.GetProperty("fields");
        var functions = meter.GetProperty("functions");
        if (fields[0].GetProperty("kind").GetString() != "TMap<EProbeMode,FNestedArray>" ||
            !fields[0].GetProperty("live").GetBoolean() || fields[1].GetProperty("live").GetBoolean() ||
            fields[1].GetProperty("defaultValue").GetString() != "1.25" ||
            meter.GetProperty("enums")[0].GetProperty("entries")[1].GetProperty("value").GetInt32() != 7 ||
            !meter.GetProperty("structs").EnumerateArray().Select(s => s.GetProperty("name").GetString()).SequenceEqual(["FItemStack", "FNestedArray"]) ||
            functions[0].GetProperty("kind").GetString() != "Delegate" ||
            functions[0].GetProperty("parameters")[1].GetProperty("type").GetString() != "AActor*" ||
            functions[1].GetProperty("kind").GetString() != "BlueprintNativeEvent" ||
            functions[1].GetProperty("result").GetString() != "TSet<UObject*>" ||
            !functions[1].GetProperty("parameters").EnumerateArray().Select(p => p.GetProperty("direction").GetString()).SequenceEqual(["in", "ref", "out"]) ||
            functions[2].GetProperty("kind").GetString() != "BlueprintImplementableEvent" ||
            components[2].GetProperty("functions")[0].GetRawText() != """{"name":"Score","kind":"Callable","argument":"Points","returnsInt":true}""")
            throw new InvalidDataException("Editor components lost property defaults, nested types or reflected method slots.");

        // Isolate each dependency so a different native requirement cannot hide a missing exclusion.
        VerifyDynamicReferences(typeof(UEditorTypedField), typeof(UEditorEmpty));
        VerifyDynamicReferences(typeof(UEditorTypedCall), typeof(UEditorEmpty));
        VerifyDynamicReferences(typeof(UEditorTypedActor), typeof(ARefTarget));
        VerifyUnusedStruct(typeof(FEditorComponentLinks), typeof(UEditorEmpty));
        VerifyDynamicReferences(typeof(ADefaultSocketOwner), typeof(UEditorSocket));
        VerifyDynamicReferences(typeof(UEditorLimits));
        VerifyNativeReferences([typeof(UEditorSelector)]);
        Reject("Duplicate generated UE class", typeof(UOrbitBlueprintComponent));
        Reject("Duplicate generated UE class", typeof(UOrbitBlueprintSceneComponent));
        Console.WriteLine("PASS  dynamic component manifest, reflected slots, native dependencies and byte-compatible actor layouts.");
    }
}

[UClass] public class UEditorEmpty : UActorComponent { }
[UClass] public sealed class UEditorSocket : USceneComponent
{
    [UFunction] public int Score(int points) => points;
}
[UClass] public sealed class UEditorMeter : UActorComponent
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public Dictionary<EProbeMode, FNestedArray> Bundles { get; set; } = [];
    [UProperty(1.25f)] public float Gain { get; private set; }
    [GeneratedBinding, UDelegate] public void Changed(string message, AActor? source) { }
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public HashSet<UObject?> Exchange(Dictionary<int, UObject?> values, ref AActor? current, out HashSet<string> ignored) =>
        Exchange_Implementation(values, ref current, out ignored);
    private HashSet<UObject?> Exchange_Implementation(Dictionary<int, UObject?> values, ref AActor? current, out HashSet<string> ignored)
    {
        ignored = [];
        return [.. values.Values];
    }
    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)] public UObject? Lookup(FItemStack source) => null;
}

[UClass] public abstract class UEditorAbstract : USceneComponent { }
[UClass] public sealed class UEditorChild : UEditorEmpty { }
[UClass] public sealed class ADefaultSocketOwner : AActor
{
    [DefaultComponent] public UEditorSocket Socket { get; private set; } = null!;
}
[UClass] public sealed class UEditorSelector : UActorComponent
{
    [UProperty] public USceneComponent? Anchor { get; private set; }
}
[UClass] public sealed class UEditorLimits : USceneComponent
{
    [UProperty(2, ClampMin = 0)] public int Radius { get; private set; }
}
[UClass] public sealed class UEditorTypedField : UActorComponent
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UEditorEmpty? Partner { get; set; }
}
[UClass] public sealed class UEditorTypedCall : USceneComponent
{
    [UFunction] public UEditorEmpty? Resolve() => null;
}
[UStruct] public struct FEditorComponentLinks
{
    [UProperty] public Dictionary<string, UEditorEmpty?> Links { get; set; }
}
[UClass] public sealed class UEditorTypedActor : UActorComponent
{
    [UFunction] public void Inspect(ARefTarget? value) { }
}
[UClass] public sealed class UOrbitBlueprintComponent : UActorComponent { }
[UClass] public sealed class UOrbitBlueprintSceneComponent : USceneComponent { }
#endif
