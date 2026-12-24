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
        VerifyNativeReferences([.. linked, typeof(LinkScript)], [.. linked, typeof(FRefGroup)],
            [.. linked, typeof(ARefComponentGroup)], [.. linked, typeof(ComponentReferenceScript)]);
        Console.WriteLine("PASS  dynamic typed references, inherited event pins, containers, cycles and transitive native fallback.");
    }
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
