#if !ORBIT_STANDALONE
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyEditorInheritance()
    {
        Type[] roots = [typeof(ASimpleParent), typeof(ASoloAbstract), typeof(AZEditorHost),
            typeof(UZBaseProbe), typeof(UEditorNotebook), typeof(UCounterBase), typeof(UEditorEmpty), typeof(UEditorAbstract)];
        Type[] family = [.. roots, typeof(ASimpleChild), typeof(AMiddleEditorHost), typeof(ALeafEditorHost),
            typeof(UPureObjectChild), typeof(UChildNotebook), typeof(UCounter), typeof(UEditorChild), typeof(UEditorSceneLeaf)];
        using var empty = JsonDocument.Parse(Manifest());
        using var before = JsonDocument.Parse(Manifest(roots));
        string json = Manifest(family);
        using var after = JsonDocument.Parse(json);
        string? hash = empty.RootElement.GetProperty("staticHash").GetString();
        if (json != Manifest([.. family.Reverse()]) || before.RootElement.GetProperty("staticHash").GetString() != hash ||
            after.RootElement.GetProperty("staticHash").GetString() != hash)
            throw new InvalidDataException("Adding an abstract base or dynamic descendant changed the native hash.");

        static Dictionary<string, JsonElement> Layouts(JsonDocument manifest) =>
            new[] { "actors", "components", "objects" }.SelectMany(section => manifest.RootElement.GetProperty(section).EnumerateArray())
                .ToDictionary(item => item.GetProperty("managedName").GetString()!, StringComparer.Ordinal);
        var original = Layouts(before);
        var layouts = Layouts(after);
        if (original.Count != roots.Length || layouts.Count != family.Length ||
            original.Any(pair => pair.Value.GetRawText() != layouts[pair.Key].GetRawText()))
            throw new InvalidDataException("A derived declaration invalidated an existing editor class.");
        foreach (var type in family)
        {
            var item = layouts[type.FullName!];
            var surface = new ScriptSurface(type);
            if (item.TryGetProperty("parent", out var parent) != (surface.ManagedBase != null) ||
                surface.ManagedBase != null && parent.GetString() != surface.ManagedBase.FullName ||
                item.TryGetProperty("abstract", out var marker) != type.IsAbstract || type.IsAbstract && !marker.GetBoolean() ||
                item.GetProperty("schema").GetString() != surface.Schema.ToString("X16") ||
                !item.GetProperty("fields").EnumerateArray().Select(f => f.GetProperty("name").GetString()).SequenceEqual(surface.Properties.Select(f => f.Name)) ||
                item.TryGetProperty("functions", out var calls) != (surface.Functions.Count > 0) ||
                surface.Functions.Count > 0 && !calls.EnumerateArray().Select(f => f.GetProperty("name").GetString()).SequenceEqual(surface.Functions.Select(f => f.Name)))
                throw new InvalidDataException($"Editor layout lost parent, abstract flag or inherited slots on {type}.");
        }

        var leaf = layouts[typeof(ALeafEditorHost).FullName!];
        if (!leaf.GetProperty("fields").EnumerateArray().Select(f => f.GetProperty("name").GetString()).SequenceEqual(["Inventory", "Weight", "Label", "Bonus"]) ||
            !leaf.GetProperty("functions").EnumerateArray().Select(f => f.GetProperty("name").GetString()).SequenceEqual(["NotifyDelta", "Score", "Modify", "Describe"]) ||
            leaf.GetProperty("functions")[1].GetProperty("argument").GetString() != "Delta" ||
            leaf.GetProperty("enums")[0].GetProperty("name").GetString() != nameof(EProbeMode) ||
            !leaf.GetProperty("structs").EnumerateArray().Select(s => s.GetProperty("name").GetString()).SequenceEqual(["FItemStack", "FNestedArray"]) ||
            new ScriptSurface(typeof(UPureObjectChild)).ObjectReferences.Count != 0 ||
            !Program.Generate(family, report: false).Contains("class UZBaseProbe;"))
            throw new InvalidDataException("Inherited functions, type dependencies or native forward declarations changed.");

        Type[] related = [typeof(ASimpleParent), typeof(ASimpleChild), typeof(ASimpleSibling),
            typeof(UEditorEmpty), typeof(UEditorChild), typeof(UTypedSibling)];
        VerifyDynamicReferences([.. related, typeof(AMetadataSibling), typeof(APreviewSibling), typeof(ADamageSibling)]);
        Type[] withDefault = [typeof(ASimpleParent), typeof(ASimpleChild), typeof(ADefaultSibling),
            typeof(UEditorEmpty), typeof(UEditorChild), typeof(UEditorSibling)];
        VerifyDynamicReferences([.. withDefault, typeof(AMetadataSibling)]);
        VerifyDynamicReferences(typeof(UEditorNotebook), typeof(UChildNotebook), typeof(UClampedNotebook));
        VerifyUnusedStruct(typeof(FEditorHostTarget), typeof(AZEditorHost), typeof(AMiddleEditorHost), typeof(ALeafEditorHost));
        // A native sibling moves its own family and dependencies, never unrelated consumers.
        VerifyReferenceGroups([.. withDefault, typeof(UNativeComponentSibling)],
            typeof(UEditorEmpty), typeof(UEditorChild), typeof(UEditorSibling), typeof(UNativeComponentSibling));
        VerifyReferenceGroups([.. related, typeof(AMetadataSibling), typeof(APreviewSibling), typeof(ANativeDamageSibling)],
            typeof(ASimpleParent), typeof(ASimpleChild), typeof(ASimpleSibling), typeof(AMetadataSibling),
            typeof(APreviewSibling), typeof(ANativeDamageSibling));
        VerifyNativeReferences(
            [typeof(ASimpleParent), typeof(ASimpleChild), typeof(ANativeDamageSibling)],
            [.. withDefault, typeof(AMetadataSibling), typeof(ANativeDamageSibling)],
            [typeof(ADeclaringClassCollision)], [typeof(UDeclaringObjectCollision)],
            [typeof(UDeclaringComponentCollision)], [typeof(UDeclaringSceneCollision)]);
        Console.WriteLine("PASS  dynamic editor inheritance, complete slots, abstract roots, stable hashes and native family fallback.");
    }
}

[UClass] public abstract class AZEditorHost : AActor<int>
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public Dictionary<EProbeMode, FNestedArray> Inventory { get; set; } = [];
    [UProperty(3)] public int Weight { get; private set; }
    [GeneratedBinding, UDelegate] public void NotifyDelta(int amount) { }
    [UFunction] public abstract int Score(int delta);
}
[UClass] public class AMiddleEditorHost : AZEditorHost
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public string Label { get; set; } = "";
    public override int Score(int amount) => amount * Weight;
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)] public int Modify(int value) => Modify_Implementation(value);
    protected virtual int Modify_Implementation(int value) => value;
}
[UClass] public sealed class ALeafEditorHost : AMiddleEditorHost
{
    [UProperty(2)] public int Bonus { get; private set; }
    protected override int Modify_Implementation(int value) => value + Bonus;
    [UFunction] public string Describe(string suffix) => Label + suffix;
}
[UClass] public sealed class UPureObjectChild : UZBaseProbe { public override int Score(int amount) => amount; }
[UClass] public sealed class UEditorSceneLeaf : UEditorAbstract { }
[UClass] public sealed class ASimpleSibling : ASimpleParent { }
[UClass] public sealed class UEditorSibling : UEditorEmpty { }
[UClass] public sealed class UNativeComponentSibling : UEditorEmpty
{
    [UProperty] public USceneComponent? Anchor { get; private set; }
}
[UClass, ActorDefaults(Tags = new[] { "Sibling" })] public sealed class AMetadataSibling : ASimpleParent { }
[UClass] public sealed class ADamageSibling : ASimpleParent
{
    public override float TakeDamage(float amount) => base.TakeDamage(amount);
}
[UClass] public sealed class ANativeDamageSibling : ASimpleParent
{
    [UProperty(0)] public int bOrbitManagedDamage { get; private set; }
}
[UClass] public sealed class APreviewSibling : ASimpleParent
{
    [EditorPreview("SiblingPreview")] public static ScenePreview PreviewSibling() => new();
}
[UClass] public sealed class ADefaultSibling : ASimpleParent
{
    [DefaultComponent] public UEditorChild Meter { get; private set; } = null!;
}
[UClass] public sealed class UTypedSibling : UEditorEmpty
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public ASimpleChild? Tracked { get; set; }
}
[UClass] public sealed class UClampedNotebook : UEditorNotebook
{
    [GeneratedBinding, UProperty(1, BlueprintReadWrite = true, ClampMax = 3)] public int Rank { get; set; }
}
[UStruct] public struct FEditorHostTarget { [UProperty] public ALeafEditorHost? Target { get; set; } }
[UClass] public sealed class ADeclaringClassCollision : AActor { [UProperty(1)] public int ManagedDeclaringClass { get; private set; } }
[UClass] public sealed class UDeclaringObjectCollision : UObject { [UFunction] public void ManagedDeclaringClass() { } }
[UClass] public sealed class UDeclaringComponentCollision : UActorComponent { [UFunction] public void ManagedDeclaringClass() { } }
[UClass] public sealed class UDeclaringSceneCollision : USceneComponent { [UFunction] public void ManagedDeclaringClass() { } }
#endif
