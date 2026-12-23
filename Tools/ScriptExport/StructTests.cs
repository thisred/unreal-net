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
        VerifyNestedProperties();
        VerifyStructCalls();
        Reject("non-null struct array", typeof(ANullableStackArray));
        Reject("non-null struct array", typeof(ANullableStackResult));
        Reject("Unsupported Blueprint argument", typeof(AJaggedStacks));
        Console.WriteLine("PASS  dynamic buffered properties, nullable objects, struct layouts and native USTRUCT export.");
    }

    private static void VerifyStructCalls()
    {
        Type[] scripts = [typeof(AStructArgument), typeof(AStackList)];
        var editor = new EditorSchema();
        string header = Program.Generate(scripts, editor, report: false);
        if (!header.Contains("TArray<FItemStack> Items;") ||
            !header.Contains("FOrbitScriptBuffer::TransferStructArray(FItemStack::StaticStruct(), &this->Items, Kind, Data, Count, bWrite)") ||
            !header.Contains("FItemStack Exchange(const TArray<FItemStack>& Values, UPARAM(ref) FItemStack& Item, TArray<FItemStack>& Previous);") ||
            !header.Contains("TArray<FItemStack> Inspect(const FItemStack& Item)") ||
            !header.Contains("this->Changed.Broadcast(orbitArg0);") ||
            !header.Contains("this->Lookup(orbitArg0)") ||
            !header.Contains("Frame.Put(2, orbitArg2)") || !header.Contains("orbitFrame.Get(2, orbitOut2)"))
        {
            throw new InvalidDataException("Incorrect USTRUCT or array signature, event or output transfer.");
        }
        using var document = JsonDocument.Parse(editor.Serialize(scripts));
        var actors = document.RootElement.GetProperty("actors");
        var calls = actors[1].GetProperty("functions");
        var parameters = calls[1].GetProperty("parameters").EnumerateArray().Select(p =>
            (p.GetProperty("type").GetString(), p.GetProperty("direction").GetString()));
        if (actors[0].GetProperty("fields")[0].GetProperty("kind").GetString() != "TArray<FItemStack>" ||
            actors[0].GetProperty("structs").GetArrayLength() != 1 ||
            actors[1].GetProperty("structs").GetArrayLength() != 1 ||
            calls[1].GetProperty("result").GetString() != "FItemStack" ||
            calls[2].GetProperty("result").GetString() != "TArray<FItemStack>" ||
            !parameters.SequenceEqual([("TArray<FItemStack>", "in"), ("FItemStack", "ref"), ("TArray<FItemStack>", "out")]))
        {
            throw new InvalidDataException("Expected an editor struct definition for both function-only and array-only Actors.");
        }
    }

    private static void VerifyNestedProperties()
    {
        Type[] scripts = [typeof(ANestedReward)];
        var editor = new EditorSchema();
        string header = Program.Generate(scripts, editor, report: false);
        if (header != Program.Generate([.. scripts, typeof(FNestedValue), typeof(FRewardSource), typeof(EProbeMode)], report: false) ||
            !header.Contains("EProbeMode Mode = EProbeMode::Idle;") ||
            !header.Contains("TObjectPtr<AActor> Target = nullptr;") ||
            !header.Contains("TObjectPtr<UObject> Asset = nullptr;") ||
            !header.Contains("TMap<int32,int32> Prices;") || !header.Contains("TSet<int32> Slots;") ||
            !header.Contains("TSet<int32> Exchange(const TSet<int32>& Ids, UPARAM(ref) TMap<int32,int32>& Values, TSet<int32>& Previous);") ||
            !header.Contains("TMap<int32,int32> Lookup(const FNestedValue& Value);") ||
            !header.Contains("FOrbitScriptBuffer::Transfer(this->Costs, Kind, Data, Count, bWrite)") ||
            header.IndexOf("struct ORBITBRIDGE_API FRewardSource", StringComparison.Ordinal) >=
                header.IndexOf("struct ORBITBRIDGE_API FNestedValue", StringComparison.Ordinal))
        {
            throw new InvalidDataException("Invalid nested UE type order, collection or object export.");
        }
        using var document = JsonDocument.Parse(editor.Serialize(scripts));
        var actor = document.RootElement.GetProperty("actors")[0];
        var structs = actor.GetProperty("structs");
        if (structs.GetArrayLength() != 3 || structs[2].GetProperty("name").GetString() != "FNestedValue" ||
            actor.GetProperty("enums")[0].GetProperty("entries")[1].GetProperty("value").GetInt32() != 7 ||
            actor.GetProperty("fields")[1].GetProperty("kind").GetString() != "TMap<int32,int32>" ||
            actor.GetProperty("functions")[0].GetProperty("result").GetString() != "TSet<int32>" ||
            actor.GetProperty("functions")[1].GetProperty("result").GetString() != "TMap<int32,int32>")
        {
            throw new InvalidDataException("Missing dynamic struct dependencies or collection declarations.");
        }
        Reject("Unsupported [UStruct]", typeof(FNestedArray));
        Reject("non-null collection", typeof(ANullableMap));
        Reject("Wrap maps", typeof(AMapDelegate));
        Reject("Unsupported Blueprint argument", typeof(ABadSet));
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
    public FNestedValue()
    {
    }

    [UProperty] public Dictionary<int, int> Prices { get; set; } = [];
    [UProperty] public HashSet<int> Slots { get; set; } = [];
    [UProperty] public FRewardSource Source { get; set; }
    [UProperty] public FItemStack Reward { get; set; }
}

[UStruct]
public struct FRewardSource
{
    [UProperty] public EProbeMode Mode { get; set; }
    [UProperty] public UObject? Asset { get; set; }
    [UProperty] public AActor? Target { get; set; }
}

[UStruct]
public struct FNestedArray
{
    [UProperty] public FItemStack[] Rewards { get; set; }
}

[UClass]
public sealed class ANestedReward : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public FNestedValue Bundle { get; set; }

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public Dictionary<int, int> Costs { get; set; } = [];

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public HashSet<int> Inventory { get; set; } = [];

    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public HashSet<int> Exchange(HashSet<int> ids, ref Dictionary<int, int> values, out HashSet<int> previous)
    {
        return Exchange_Implementation(ids, ref values, out previous);
    }

    private HashSet<int> Exchange_Implementation(HashSet<int> ids, ref Dictionary<int, int> values, out HashSet<int> previous)
    {
        previous = [.. values.Keys];
        return ids;
    }

    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)]
    public Dictionary<int, int> Lookup(FNestedValue value)
    {
        return [];
    }
}

[UClass]
public sealed class ANullableMap : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public Dictionary<int, int>? Prices { get; set; }
}

[UClass]
public sealed class AMapDelegate : AActor
{
    [GeneratedBinding, UDelegate]
    public void Changed(Dictionary<int, int> values)
    {
    }
}

[UClass]
public sealed class ABadSet : AActor
{
    [UFunction]
    public void UpdateSet(HashSet<float> ids)
    {
    }
}

[UClass]
public sealed class AStructArgument : AActor
{
    [GeneratedBinding, UDelegate]
    public void Changed(FItemStack[] values)
    {
    }

    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public FItemStack Exchange(FItemStack[] values, ref FItemStack item, out FItemStack[] previous)
    {
        return Exchange_Implementation(values, ref item, out previous);
    }

    private FItemStack Exchange_Implementation(FItemStack[] values, ref FItemStack item, out FItemStack[] previous)
    {
        previous = [item];
        item = values[0];
        return item;
    }

    [UFunction]
    public FItemStack[] Inspect(FItemStack item)
    {
        return [item];
    }

    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)]
    public FItemStack Lookup(FItemStack[] items)
    {
        return default;
    }
}

[UClass]
public sealed class AStackList : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public FItemStack[] Items { get; set; } = [];
}

[UClass]
public sealed class ANullableStackArray : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public FItemStack[]? Items { get; set; }
}

[UClass]
public sealed class ANullableStackResult : AActor
{
    [UFunction]
    public FItemStack[]? Inspect()
    {
        return null;
    }
}

[UClass]
public sealed class AJaggedStacks : AActor
{
    [UFunction]
    public void Inspect(FItemStack[][] items)
    {
    }
}
#endif
