#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyFormerNames()
    {
        Type[] owners = [typeof(ARenameShelf), typeof(ARenameParent), typeof(URenameLedger)];
        VerifyDynamicReferences(owners);
        string manifest = Manifest(owners);
        if (manifest != Manifest([.. owners, typeof(FRenameRow), typeof(FRenameRowSet)]))
            throw new InvalidDataException("Explicit discovery of renamed structs changed the editor layout.");
        using var json = JsonDocument.Parse(manifest);
        var actors = json.RootElement.GetProperty("actors");
        var parent = actors[0];
        var shelf = actors[1];
        var fields = shelf.GetProperty("fields");
        var structs = shelf.GetProperty("structs");
        var call = shelf.GetProperty("functions")[0];
        var parameters = call.GetProperty("parameters");
        var ledger = json.RootElement.GetProperty("objects")[0];
        const string shape = "orbit-actor-v2/Orbit.ScriptExport.ARenameParent|read:bool:bActive=true|formerName:bEnabled";
        ulong schema = BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape)));
        if (parent.GetProperty("schema").GetString() != schema.ToString("X16") ||
            parent.GetProperty("fields")[0].GetRawText() != fields[0].GetRawText() ||
            fields[0].GetProperty("formerName").GetString() != "bEnabled" ||
            fields[1].GetProperty("kind").GetString() != "TMap<int32,FPreviousRow>" ||
            fields[1].GetProperty("formerName").GetString() != "PreviousIndex" ||
            fields[1].GetProperty("editCondition").GetString() != "bActive" ||
            fields[2].GetProperty("kind").GetString() != "FRenameRowSet" ||
            fields[2].TryGetProperty("formerName", out _) ||
            ledger.GetProperty("fields")[0].GetProperty("kind").GetString() != "TArray<FPreviousRow>" ||
            structs.GetArrayLength() != 2 || structs[0].GetProperty("name").GetString() != "FPreviousRow" ||
            structs[0].GetProperty("displayName").GetString() != nameof(FRenameRow) ||
            structs[0].GetProperty("fields")[0].GetRawText() != """{"name":"Active","type":"bool","formerName":"Enabled"}""" ||
            structs[0].GetProperty("fields")[1].GetRawText() != """{"name":"Quantity","type":"int32","formerName":"Stock"}""" ||
            structs[1].GetProperty("name").GetString() != nameof(FRenameRowSet) || structs[1].TryGetProperty("displayName", out _) ||
            structs[1].GetProperty("fields")[0].GetProperty("type").GetString() != "TMap<FString,FPreviousRow>" ||
            structs[1].GetProperty("fields")[1].GetProperty("type").GetString() != "TArray<FPreviousRow>" ||
            call.GetProperty("result").GetString() != "TArray<FPreviousRow>" ||
            !parameters.EnumerateArray().Select(p => p.GetProperty("type").GetString())
                .SequenceEqual(["TMap<int32,FPreviousRow>", "FPreviousRow", "FRenameRowSet"]))
            throw new InvalidDataException("A former name changed a slot or failed to preserve an exact struct token.");

        string header = Program.Generate(owners, report: false);
        if (header.Contains("FPreviousRow") || header.Contains("PreviousIndex") || header.Contains("bEnabled") ||
            !header.Contains("struct ORBITBRIDGE_API FRenameRow") || !header.Contains("TArray<FRenameRow> Rows;") ||
            !header.Contains("TMap<int32,FRenameRow> Index;") || !header.Contains("TArray<FRenameRow> Exchange(") ||
            !header.Contains("bool bActive = true;") || !header.Contains($"case -1: Out = 0x{schema:X16}ULL;"))
            throw new InvalidDataException("A persisted editor alias leaked into the generated C++ API.");

        Reject("Invalid [FormerlySerializedAs]", typeof(ACaseRename));
        Reject("Invalid [FormerlySerializedAs]", typeof(FCaseRename));
        Reject("Invalid [FormerlySerializedAs]", typeof(FCaseMember));
        Reject("Invalid [FormerlySerializedAs]", typeof(FBadIdentifier));
        Reject("Invalid [FormerlySerializedAs]", typeof(FInvalidPrefix));
        Reject("Invalid [FormerlySerializedAs]", typeof(FReservedAlias));
        Reject("requires a [UProperty]", typeof(ANonReflectedRename));
        Reject("requires a [UStruct]", Program.SelectScripts([typeof(FUnmarkedRename)]));
        Reject("Conflicting former property", typeof(ADuplicateOld));
        Reject("Conflicting former property", typeof(ARenameParent), typeof(AInheritedConflict));
        Reject("Conflicting former property", typeof(ANameOverlap));
        Reject("Conflicting former struct member", typeof(FMemberOverlap));
        Reject("Conflicting former struct name", typeof(FRenameRow), typeof(FPreviousRow));
        Reject("Conflicting former struct name", typeof(FRenameRow), typeof(FAliasOverlap));
        Reject("Conflicting former struct name", typeof(FRenameRow), typeof(APreviousRow));
        Console.WriteLine("PASS  former property names, persistent struct tokens, inherited slots, native names and collision checks.");
    }
}

[UStruct, FormerlySerializedAs("FPreviousRow")] public struct FRenameRow
{
    [UProperty, FormerlySerializedAs("Stock")] public int Quantity { get; set; }
    [UProperty, FormerlySerializedAs("Enabled")] public bool Active { get; set; }
}
[UStruct] public struct FRenameRowSet
{
    [UProperty] public Dictionary<string, FRenameRow> ByName { get; set; }
    [UProperty] public FRenameRow[] Rows { get; set; }
}
[UClass] public class ARenameParent : AActor
{
    [UProperty(true), FormerlySerializedAs("Enabled")] public bool Active { get; private set; }
}
[UClass] public sealed class ARenameShelf : ARenameParent
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true, EditCondition = nameof(Active)), FormerlySerializedAs("PreviousIndex")]
    public Dictionary<int, FRenameRow> Index { get; set; } = [];
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FRenameRowSet Items { get; set; }
    [UFunction] public FRenameRow[] Exchange(Dictionary<int, FRenameRow> rows, ref FRenameRow selected, out FRenameRowSet previous)
    {
        previous = Items;
        return [selected];
    }
}
[UClass] public sealed class URenameLedger : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FRenameRow[] Rows { get; set; } = [];
}
[UClass] public sealed class ACaseRename : AActor
{
    [UProperty(1), FormerlySerializedAs("count")] public int Count { get; set; }
}
[UStruct, FormerlySerializedAs("FcaseRename")] public struct FCaseRename { [UProperty] public int Stock { get; set; } }
[UStruct] public struct FCaseMember { [UProperty, FormerlySerializedAs("stock")] public int Stock { get; set; } }
[UStruct, FormerlySerializedAs("F../Data")] public struct FBadIdentifier { [UProperty] public int Stock { get; set; } }
[UStruct, FormerlySerializedAs("BadPrefix")] public struct FInvalidPrefix { [UProperty] public int Stock { get; set; } }
[UStruct, FormerlySerializedAs("FText")] public struct FReservedAlias { [UProperty] public int Stock { get; set; } }
[UClass] public sealed class ANonReflectedRename : AActor
{
    [FormerlySerializedAs("Stock")] public int Count { get; set; }
}
[FormerlySerializedAs("FPreviousRow")] public struct FUnmarkedRename { }
[UClass] public sealed class ADuplicateOld : AActor
{
    [UProperty(1), FormerlySerializedAs("Stock")] public int Count { get; set; }
    [UProperty(true), FormerlySerializedAs("stock")] public bool Active { get; set; }
}
[UClass] public sealed class AInheritedConflict : ARenameParent
{
    [UProperty(1)] public int bEnabled { get; set; }
}
[UClass] public sealed class ANameOverlap : AActor
{
    [UProperty(1), FormerlySerializedAs("Stock")] public int Count { get; set; }
    [UProperty(1), FormerlySerializedAs("Count")] public int Total { get; set; }
}
[UStruct] public struct FMemberOverlap
{
    [UProperty] public int Before { get; set; }
    [UProperty, FormerlySerializedAs("Before")] public int After { get; set; }
}
[UStruct] public struct FPreviousRow { [UProperty] public int Stock { get; set; } }
[UStruct, FormerlySerializedAs("FPreviousRow")] public struct FAliasOverlap { [UProperty] public int Stock { get; set; } }
[UClass] public sealed class APreviousRow : AActor { }
#endif
