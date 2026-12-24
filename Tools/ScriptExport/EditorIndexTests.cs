#if !ORBIT_STANDALONE
using System.Text.Json;
using Microsoft.CodeAnalysis.CSharp;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyEditorIndex()
    {
        Type[] types = [typeof(AIndexReader), typeof(ASimpleParent), typeof(AViewLeaf), typeof(ADefaultCommander),
            typeof(ARunnerBase), typeof(EProbeMode), typeof(FRenameRow), typeof(UEmptyProbe), typeof(URefLogic),
            typeof(URefLogicBase), typeof(URefMount), typeof(Other.URefLogicBase), typeof(string)];
        string root = AppContext.BaseDirectory;
        string index = EditorIndex.Serialize(types, root);
        if (index != EditorIndex.Serialize(types.Reverse(), root) ||
            EditorIndex.Serialize([], root) != """{"types":[]}""")
            throw new InvalidDataException("Non-deterministic or non-empty blank type index.");
        using var document = JsonDocument.Parse(index);
        var rows = document.RootElement.GetProperty("types").EnumerateArray()
            .ToDictionary(row => row.GetProperty("name").GetString()!);
        string[] Dependencies(Type owner) => rows[owner.FullName!].GetProperty("dependencies")
            .EnumerateArray().Select(e => e.GetString()!).ToArray();
        Type[] direct = [typeof(ASimpleParent), typeof(AViewLeaf), typeof(EProbeMode), typeof(FRenameRow),
            typeof(UEmptyProbe), typeof(URefLogic), typeof(URefMount)];
        if (rows.Count != types.Length - 1 || !rows.Keys.SequenceEqual(rows.Keys.Order(StringComparer.Ordinal)) ||
            !Dependencies(typeof(AIndexReader)).SequenceEqual(direct.Select(t => t.FullName)) ||
            !Dependencies(typeof(URefLogic)).SequenceEqual([typeof(URefLogicBase).FullName, typeof(URefMount).FullName]) ||
            !Dependencies(typeof(URefMount)).SequenceEqual([typeof(URefLogic).FullName]) ||
            rows.Values.Any(row => row.GetProperty("line").GetInt32() != 0 || row.GetProperty("file").GetString() != "") ||
            !rows.Values.Select(e => e.GetProperty("kind").GetString()).ToHashSet().SetEquals(
                ["Actor", "Pawn", "Character", "PlayerController", "Object", "ActorComponent", "SceneComponent", "Struct", "Enum"]))
            throw new InvalidDataException("Incorrect type kinds, unloaded sources or direct dependency graph.");

        const string source = """
            namespace @Orbit { namespace ScriptExport {
                // [UClass] class AIndexReader {}
                class Other { class AIndexReader {} }
                class AIndexReader<T> {}
            #if GAME_PATCH
                [UClass] partial class AIndexReader {}
            #else
                [Orbit.Contracts.UClassAttribute]
                partial class AIndexReader {}
            #endif
            }}
            """;
        foreach (bool patch in new[] { false, true })
        {
            var options = CSharpParseOptions.Default.WithPreprocessorSymbols(patch ? ["GAME_PATCH"] : Array.Empty<string>());
            const string file = "Features/Inventory/Managed/Types.cs";
            var declarations = EditorIndex.Declarations([
                CSharpSyntaxTree.ParseText("namespace Orbit.ScriptExport; partial class AIndexReader {}", path: "A.cs"),
                CSharpSyntaxTree.ParseText(source, options, file)]);
            if (declarations.Count != 2 ||
                declarations[typeof(AIndexReader).FullName!] != new EditorIndex.Location(file, patch ? 6 : 9, true))
                throw new InvalidDataException("Wrong active declaration or partial class location.");
        }
        Console.WriteLine("PASS  editor type index, declared dependencies, partial declarations and conditional source locations.");
    }
}

[UClass]
public sealed class AIndexReader : ASimpleParent
{
    public EProbeMode Mode;
    public Dictionary<int, FRenameRow[]> Items { get; } = [];
    [ActorClassProperty(typeof(AViewLeaf))] public ActorClass? View { get; private set; }
    private URefLogic? Inspect(URefMount?[] mounts, ref UEmptyProbe? state, AIndexReader self) => null;
}
#endif
