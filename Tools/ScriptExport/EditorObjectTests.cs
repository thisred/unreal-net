#if !ORBIT_STANDALONE
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyEditorObjects()
    {
        Type[] previous = [typeof(AEditorFields), typeof(UEditorEmpty)];
        string legacy = Manifest(previous);
        using var baseline = JsonDocument.Parse(legacy);
        string componentSchema = new ScriptSurface(typeof(UEditorEmpty)).Schema.ToString("X16");
        string component = $$"""{"managedName":"Orbit.ScriptExport.UEditorEmpty","nativeName":"UEditorEmpty","kind":"ActorComponent","schema":"{{componentSchema}}","fields":[]}""";
        if (!legacy.EndsWith($$""","components":[{{component}}]}""", StringComparison.Ordinal))
            throw new InvalidDataException("Projects without editor objects must retain their previous manifest bytes.");

        Type[] objects = [typeof(UEditorNotebook), typeof(UEmptyProbe), typeof(UObjectEventsProbe)];
        Type[] scripts = [.. previous, .. objects, typeof(FItemStack), typeof(EProbeMode), typeof(FNestedArray)];
        string json = Manifest(scripts);
        using var document = JsonDocument.Parse(json);
        var root = document.RootElement;
        if (json != Manifest([.. scripts.Reverse()]) ||
            root.GetProperty("staticHash").GetString() != baseline.RootElement.GetProperty("staticHash").GetString() ||
            root.GetProperty("actors").GetRawText() != baseline.RootElement.GetProperty("actors").GetRawText() ||
            root.GetProperty("components").GetRawText() != $"[{component}]")
            throw new InvalidDataException("Dynamic objects changed the native hash or pre-existing editor declarations.");

        var layouts = root.GetProperty("objects");
        if (layouts.GetArrayLength() != objects.Length || layouts[1].GetProperty("fields").GetArrayLength() != 0 ||
            layouts[1].TryGetProperty("functions", out _))
            throw new InvalidDataException("Expected an empty editor object with no function declaration.");
        for (int i = 0; i < objects.Length; i++)
        {
            var type = objects[i];
            var item = layouts[i];
            if (item.GetProperty("kind").GetString() != "Object" || item.GetProperty("nativeName").GetString() != type.Name ||
                item.GetProperty("managedName").GetString() != type.FullName ||
                item.GetProperty("schema").GetString() != new ScriptSurface(type).Schema.ToString("X16"))
                throw new InvalidDataException($"Wrong editor object route or schema for {type}.");
        }

        var fields = layouts[0].GetProperty("fields");
        var functions = layouts[2].GetProperty("functions");
        if (!fields.EnumerateArray().All(f => f.GetProperty("live").GetBoolean()) ||
            !fields.EnumerateArray().Select(f => f.GetProperty("kind").GetString()).SequenceEqual(
                ["TObjectPtr<AActor>", "TMap<EProbeMode,FNestedArray>", "int32", "TObjectPtr<UObject>"]) ||
            fields[2].GetProperty("defaultValue").GetString() != "3" ||
            layouts[0].GetProperty("enums")[0].GetProperty("name").GetString() != nameof(EProbeMode) ||
            !layouts[0].GetProperty("structs").EnumerateArray().Select(s => s.GetProperty("name").GetString()).SequenceEqual(["FItemStack", "FNestedArray"]) ||
            functions[0].GetProperty("kind").GetString() != "BlueprintNativeEvent" ||
            functions[1].GetProperty("kind").GetString() != "Delegate" ||
            functions[2].GetProperty("parameters")[2].GetProperty("direction").GetString() != "out" ||
            functions[6].GetProperty("kind").GetString() != "BlueprintImplementableEvent")
            throw new InvalidDataException("Editor object properties, dependent types or event slots changed.");

        VerifyDynamicReferences(typeof(UObjectDirectLink), typeof(UEmptyProbe));
        VerifyDynamicReferences(typeof(AObjectPinOwner), typeof(UEmptyProbe));
        VerifyDynamicReferences(typeof(UObjectNestedLink), typeof(UEmptyProbe));
        VerifyUnusedStruct(typeof(FObjectLinkGroup), typeof(UEmptyProbe));
        VerifyDynamicReferences(typeof(UInventoryProbe), typeof(UObjectLimits));
        VerifyNativeReferences([typeof(UObjectFieldConflict)],
            [typeof(UObjectCallConflict)], [typeof(UObjectGraphConflict)], [typeof(UObjectScalarPin)], [typeof(UObjectFramePin)]);
        Reject("Duplicate generated UE class", typeof(UOrbitBlueprintObject));
        Console.WriteLine("PASS  dynamic UObject layouts, K2 naming, typed dependencies, nested structs and native fallback.");
    }
}

[UClass] public class UEditorNotebook : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public AActor? Ally { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public Dictionary<EProbeMode, FNestedArray> Bundles { get; set; } = [];
    [GeneratedBinding, UProperty(3, BlueprintReadWrite = true)] public int SelfCount { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UObject? Target { get; set; }
    [UFunction] public int CountItems(int selfValue) => selfValue + SelfCount;
}
[UClass] public sealed class UChildNotebook : UEditorNotebook { }
[UClass] public sealed class UOrbitBlueprintObject : UObject { }
[UClass] public sealed class UObjectLimits : UObject
{
    [GeneratedBinding, UProperty(3, BlueprintReadWrite = true, ClampMin = 1)] public int Level { get; set; }
}
[UClass] public sealed class UObjectFieldConflict : UObject
{
    [GeneratedBinding, UProperty(0, BlueprintReadWrite = true)] public int ManagedSchema { get; set; }
}
[UClass] public sealed class UObjectCallConflict : UObject
{
    [UFunction] public int DispatchManagedFrame() => 0;
}
[UClass] public sealed class UObjectGraphConflict : UObject
{
    [UFunction] public void ExecuteUbergraph() { }
}
[UClass] public sealed class UObjectScalarPin : UObject { [UFunction] public int MeasureCount(int self) => self; }
[UClass] public sealed class UObjectFramePin : UObject
{
    [GeneratedBinding, UDelegate] public void Changed(string outputDelegate) { }
}
[UClass] public sealed class UObjectDirectLink : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UEmptyProbe? Other { get; set; }
}
[UClass] public sealed class AObjectPinOwner : AActor { [UFunction] public void Select(UEmptyProbe? item) { } }
[UStruct] public struct FObjectLinkRow { [UProperty] public HashSet<UEmptyProbe?> Links { get; set; } }
[UStruct] public struct FObjectLinkGroup { [UProperty] public FObjectLinkRow[] Rows { get; set; } }
[UClass] public sealed class UObjectNestedLink : UObject { [UFunction] public FObjectLinkGroup ReadGroup() => default; }
#endif
