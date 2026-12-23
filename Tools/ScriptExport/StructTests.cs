#if !ORBIT_STANDALONE
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyStructProperties()
    {
        Type[] scripts = [typeof(FItemStack), typeof(AInventoryProbe), typeof(ABufferProbe)];
        var editor = new EditorSchema();
        string header = Program.Generate(scripts, editor, report: false);
        if (header != Program.Generate([typeof(ABufferProbe), typeof(AInventoryProbe)], report: false) ||
            !header.Contains("USTRUCT(BlueprintType)\nstruct ORBITBRIDGE_API FItemStack") ||
            !header.Contains("bool IsRare = false;") || !header.Contains("FItemStack Reward;") ||
            !header.Contains("FOrbitScriptBuffer::TransferStruct(FItemStack::StaticStruct(), &this->Reward, Kind, Data, Count, bWrite)") ||
            !header.Contains("TObjectPtr<UObject> Asset = nullptr;") ||
            !header.Contains("FOrbitScriptBuffer::Transfer(this->Asset, Kind, Data, Count, bWrite)"))
        {
            throw new InvalidDataException("Unexpected native UE struct or object property export.");
        }

        using var document = JsonDocument.Parse(editor.Serialize(scripts));
        using var empty = JsonDocument.Parse(new EditorSchema().Serialize([]));
        var actors = document.RootElement.GetProperty("actors");
        var structure = actors[1].GetProperty("structs")[0];
        var fields = structure.GetProperty("fields").EnumerateArray().Select(field =>
            (field.GetProperty("name").GetString(), field.GetProperty("type").GetString()));
        if (document.RootElement.GetProperty("staticHash").GetString() != empty.RootElement.GetProperty("staticHash").GetString() ||
            actors.GetArrayLength() != 2 || actors[0].GetProperty("fields").GetArrayLength() != 5 ||
            actors[0].TryGetProperty("structs", out _) || structure.GetProperty("name").GetString() != "FItemStack" ||
            actors[1].GetProperty("fields")[0].GetProperty("kind").GetString() != "TObjectPtr<UObject>" ||
            actors[1].GetProperty("fields")[1].GetProperty("kind").GetString() != "FItemStack" ||
            !fields.SequenceEqual([("Count", "int32"), ("Ids", "TArray<int32>"), ("IsRare", "bool"),
                ("Label", "FString"), ("Offset", "FVector"), ("Weight", "float")]))
        {
            throw new InvalidDataException("Unexpected dynamic UE struct member order, buffered properties or native hash.");
        }
        Reject("only [UProperty]", typeof(FHiddenData));
        Reject("auto-property", typeof(FPrivateSetter));
        Reject("Unsupported [UStruct]", typeof(FNestedValue));
        Reject("Unsupported Blueprint argument", typeof(AStructArgument));
        Console.WriteLine("PASS  dynamic buffered properties, nullable objects, struct layouts and native USTRUCT export.");
    }
}

[UStruct]
public struct FItemStack
{
    public FItemStack()
    {
    }

    [UProperty] public float Weight { get; set; }
    [UProperty] public int Count { get; set; }
    [UProperty] public string Label { get; set; } = "";
    [UProperty] public bool IsRare { get; set; }
    [UProperty] public FVector Offset { get; set; }
    [UProperty] public int[] Ids { get; set; } = [];
}

[UClass]
public sealed class AInventoryProbe : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public FItemStack Reward { get; set; }

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public UObject? Asset { get; set; }
}

[UStruct]
public struct FHiddenData
{
    [UProperty] public int Count { get; set; }
    public float Weight;
}

[UStruct]
public struct FPrivateSetter
{
    [UProperty] public int Count { get; private set; }
}

[UStruct]
public struct FNestedValue
{
    [UProperty] public FItemStack Reward { get; set; }
}

[UClass]
public sealed class AStructArgument : AActor
{
    [UFunction]
    public void Inspect(FItemStack reward)
    {
    }
}
#endif
