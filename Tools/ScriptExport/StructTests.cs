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
