#if !ORBIT_STANDALONE
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyDynamicReferences(params Type[] types)
    {
        string json = Manifest(types);
        using var document = JsonDocument.Parse(json);
        using var empty = JsonDocument.Parse(Manifest());
        var root = document.RootElement;
        if (json != Manifest([.. types.Reverse()]) ||
            root.GetProperty("staticHash").GetString() != empty.RootElement.GetProperty("staticHash").GetString())
            throw new InvalidDataException($"Editor references changed the native hash or depended on input order: {types[0]}.");
        var classes = new[] { "actors", "components", "objects" }
            .Where(section => root.TryGetProperty(section, out _))
            .SelectMany(section => root.GetProperty(section).EnumerateArray())
            .ToDictionary(item => item.GetProperty("managedName").GetString()!, StringComparer.Ordinal);
        if (types.Length != classes.Count)
            throw new InvalidDataException($"Expected all linked editor classes for {types[0]}.");
        foreach (var type in types)
        {
            var item = classes[type.FullName!];
            var surface = new ScriptSurface(type);
            var expected = surface.ObjectReferences.Select(t => t.FullName).Order(StringComparer.Ordinal);
            if (item.TryGetProperty("references", out var refs) != (surface.ObjectReferences.Count != 0) ||
                surface.ObjectReferences.Count != 0 && !refs.EnumerateArray().Select(r => r.GetString()).SequenceEqual(expected))
                throw new InvalidDataException($"Incorrect reference list on {type}.");
        }
    }

    private static void VerifyEditorReferences()
    {
        // UFirstLink refers to itself and USecondLink. URefLogic and URefMount refer to each other.
        Type[] targets = [typeof(ARefTarget), typeof(UFirstLink), typeof(USecondLink),
            typeof(URefLogicBase), typeof(URefLogic), typeof(URefMountBase), typeof(URefMount)];
        Type[] linked = [.. targets, typeof(AEditorLinks), typeof(AEditorLinksChild)];
        VerifyDynamicReferences(linked);
        using var before = JsonDocument.Parse(Manifest(targets));
        using var after = JsonDocument.Parse(Manifest(linked));
        foreach (var section in new[] { "objects", "components" })
            if (before.RootElement.GetProperty(section).GetRawText() != after.RootElement.GetProperty(section).GetRawText())
                throw new InvalidDataException("A new consumer changed an existing dynamic target layout.");

        var actors = after.RootElement.GetProperty("actors");
        var hub = actors[0];
        var expected = new[] { typeof(ARefTarget), typeof(UFirstLink), typeof(URefLogic), typeof(URefLogicBase),
            typeof(URefMount), typeof(URefMountBase), typeof(USecondLink) }.Select(t => t.FullName);
        var methods = hub.GetProperty("functions");
        if (!hub.GetProperty("references").EnumerateArray().Select(r => r.GetString()).SequenceEqual(expected) ||
            hub.GetProperty("references").GetRawText() != actors[1].GetProperty("references").GetRawText() ||
            !hub.GetProperty("fields").EnumerateArray().Select(f => f.GetProperty("kind").GetString()).SequenceEqual(
                ["TMap<FString,TObjectPtr<URefMount>>", "TArray<TObjectPtr<URefLogic>>", "TSet<TObjectPtr<UFirstLink>>", "TObjectPtr<ARefTarget>"]) ||
            methods[0].GetProperty("kind").GetString() != "Delegate" ||
            methods[0].GetProperty("parameters")[0].GetProperty("type").GetString() != "USecondLink*" ||
            methods[1].GetProperty("kind").GetString() != "BlueprintNativeEvent" ||
            methods[1].GetProperty("result").GetString() != "UFirstLink*" ||
            !methods[1].GetProperty("parameters").EnumerateArray().Select(p => p.GetProperty("type").GetString())
                .SequenceEqual(["ARefTarget*", "URefMountBase*", "URefLogicBase*"]) ||
            !methods[1].GetProperty("parameters").EnumerateArray().Select(p => p.GetProperty("direction").GetString())
                .SequenceEqual(["in", "ref", "out"]) ||
            methods[2].GetProperty("result").GetString() != "TArray<ARefTarget*>" ||
            methods[2].GetProperty("parameters")[0].GetProperty("type").GetString() != "TMap<int32,URefLogic*>" ||
            methods[2].GetProperty("parameters")[1].GetProperty("type").GetString() != "TSet<URefMount*>")
            throw new InvalidDataException("Typed inherited fields, event pins or collections changed during editor export.");

        // A single incoming native dependency must reach the other families through the hub.
        VerifyDynamicReferences([.. linked, typeof(ARefComponentGroup)]);
        VerifyNativeReferences([.. linked, typeof(LinkScript)], [.. linked, typeof(ComponentReferenceScript)]);
        Console.WriteLine("PASS  dynamic typed references, inherited event pins, containers, cycles and transitive native fallback.");
    }

    private static void VerifyUnusedStruct(Type structure, params Type[] targets)
    {
        Type[] scripts = [.. targets, structure];
        if (Manifest(targets) != Manifest(scripts) ||
            !Program.Generate(scripts, report: false).Contains($"struct ORBITBRIDGE_API {structure.Name}"))
            throw new InvalidDataException($"Unused {structure} must remain in the full header without affecting the editor.");
    }

    private static void VerifyEditorStructReferences()
    {
        Type[] scripts = [typeof(ARefTarget), typeof(UEmptyProbe), typeof(URefLogicBase), typeof(URefMountBase),
            typeof(UEditorRoster), typeof(UEditorRosterChild)];
        VerifyDynamicReferences(scripts);
        string json = Manifest(scripts);
        if (json != Manifest([.. scripts, typeof(FEditorRosterGroup), typeof(FObjectLinkGroup), typeof(FComponentLinkGroup)]))
            throw new InvalidDataException("Explicit struct discovery changed the owner manifest.");
        using var document = JsonDocument.Parse(json);
        var owners = document.RootElement.GetProperty("objects").EnumerateArray()
            .Where(o => o.GetProperty("nativeName").GetString() != nameof(UEmptyProbe)).ToArray();
        foreach (var owner in owners)
        {
            var expected = scripts.Where(t => t != typeof(UEditorRosterChild)).Select(t => t.FullName).Order(StringComparer.Ordinal);
            var structures = owner.GetProperty("structs").EnumerateArray().ToArray();
            var tokens = structures.SelectMany(s => s.GetProperty("fields").EnumerateArray())
                .Select(f => f.GetProperty("type").GetString()).ToHashSet();
            if (!owner.GetProperty("references").EnumerateArray().Select(r => r.GetString()).SequenceEqual(expected) ||
                owner.GetProperty("fields")[0].GetProperty("kind").GetString() != "TMap<int32,FEditorRosterGroup>" ||
                structures[^1].GetProperty("name").GetString() != nameof(FEditorRosterGroup) ||
                !tokens.IsSupersetOf(["TArray<TObjectPtr<UEditorRoster>>", "TObjectPtr<URefMountBase>",
                    "TMap<FString,TObjectPtr<URefLogicBase>>", "TSet<TObjectPtr<UEmptyProbe>>", "TObjectPtr<ARefTarget>"]))
                throw new InvalidDataException("Missing typed struct dependencies or inherited slots.");
        }
        // Either a native target or a native consumer forces the whole group back to UHT.
        VerifyNativeReferences([.. scripts, typeof(ActorReferenceScript)], [.. scripts, typeof(ANativeRosterReader)]);
        Console.WriteLine("PASS  dynamic typed structs, nested collections, inherited self references and native fallback.");
    }
}

[UStruct] public struct FEditorRosterGroup
{
    [UProperty] public FRefGroup Actors { get; set; }
    [UProperty] public FComponentLinkGroup Components { get; set; }
    [UProperty] public FObjectLinkGroup Objects { get; set; }
    [UProperty] public UEditorRoster?[] Owners { get; set; }
}
[UClass] public class UEditorRoster : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public Dictionary<int, FEditorRosterGroup> Teams { get; set; } = [];
}
[UClass] public sealed class UEditorRosterChild : UEditorRoster { }
[UClass, ActorDefaults(TickGroup = ScriptTickGroup.PostPhysics)] public sealed class ANativeRosterReader : AActor
{
    public override float TakeDamage(float amount) => base.TakeDamage(amount);
    [UFunction] public FEditorRosterGroup ReadRoster() => default;
}

[UClass] public class AEditorLinks : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public Dictionary<string, URefMount?> Mounts { get; set; } = [];
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public URefLogic?[] Parts { get; set; } = [];
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public HashSet<UFirstLink?> Seen { get; set; } = [];
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public ARefTarget? Target { get; set; }
    [GeneratedBinding, UDelegate] public void Changed(USecondLink? link) { }
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public UFirstLink? Exchange(ARefTarget? source, ref URefMountBase? socket, out URefLogicBase? part) =>
        Exchange_Implementation(source, ref socket, out part);
    private UFirstLink? Exchange_Implementation(ARefTarget? source, ref URefMountBase? socket, out URefLogicBase? part)
    {
        part = null;
        return null;
    }
    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)]
    public ARefTarget?[] Locate(Dictionary<int, URefLogic?> inputs, out HashSet<URefMount?> other)
    {
        other = [];
        return [];
    }
}
[UClass] public sealed class AEditorLinksChild : AEditorLinks { }
#endif
