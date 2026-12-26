using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyFunctionFrames()
    {
        var surface = new ScriptSurface(typeof(AFrameProbe));
        string output = Program.Generate([typeof(AFrameProbe)]);
        string[] expected =
        [
            "enum class EProbeMode : uint8",
            "DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOrbitFrameProbe_Changed, const FString&, Label, const TArray<int32>&, Values, AActor*, Source);",
            "this->Changed.Broadcast(orbitArg0, orbitArg1, orbitArg2);",
            "FString Evaluate(const FString& Label, FVector Offset, AActor* Source, EProbeMode Mode, UPARAM(ref) int32& Total, TArray<int32>& Values);",
            "virtual FString Evaluate_Implementation(const FString& Label, FVector Offset, AActor* Source, EProbeMode Mode, int32& Total, TArray<int32>& Values)",
            "orbitFrame.Put(4, Total)", "orbitFrame.Get(4, orbitOut4)", "orbitFrame.Get(5, orbitOut5)",
            "orbitFrame.Get(16, orbitResult)", "Frame.Get(4, orbitArg4)", "Frame.Put(4, orbitArg4)", "Frame.Put(5, orbitArg5)",
            "Frame.Put(16, orbitResult)", "bool Inspect(float Ratio, bool Enabled)", "FVector Query();",
            "int32 Scalar(int32 Count)", "return CallScriptFunction(4, Count);",
            "FOrbitCallFrame::Reject(this, TEXT(\"Evaluate\"), TEXT(\"input Source\"))",
            "FOrbitCallFrame::Reject(this, TEXT(\"Evaluate\"), TEXT(\"output Values\"))",
            "FOrbitCallFrame::Reject(this, TEXT(\"Evaluate\"), TEXT(\"return value conversion\"))"
        ];
        foreach (string fragment in expected)
        {
            if (!output.Contains(fragment, StringComparison.Ordinal))
            {
                throw new InvalidDataException($"Missing generated binding '{fragment}'.");
            }
        }
        if (output != Program.Generate([typeof(EProbeMode), typeof(AFrameProbe)]) ||
            output.Contains("orbitFrame.Put(5, Values)") || output.Contains("Frame.Get(5, orbitArg5)") ||
            output.Contains("InvokeScriptEvent(") || output.Contains("Query_Implementation") ||
            output.IndexOf("Total = MoveTemp", StringComparison.Ordinal) < output.IndexOf("orbitFrame.Get(16", StringComparison.Ordinal) ||
            surface.Functions.Count(ScriptSurface.UsesFrame) != 4)
        {
            throw new InvalidDataException("Incorrect frame selection, output direction or partial writeback.");
        }
        Reject("parameter direction", typeof(AInputReference));
        Reject("parameter direction", typeof(ADelegateReference));
        Reject("parameter name", typeof(ANameCollision));
        Reject("Expected string", typeof(ANullableText));
        Reject("Missing or invalid", typeof(AWrongDirection));
        Reject("Invalid Blueprint signature", typeof(AOversizedDelegate));
        Reject("Invalid Blueprint signature", typeof(AOversizedFunction));
        VerifyObjectFrames();
        Console.WriteLine("PASS  framed calls, atomic ref/out writeback, enum discovery, typed events and multicast delegates.");
    }

    private static void VerifyObjectFrames()
    {
        string output = Program.Generate([typeof(AObjectFrameProbe)]);
        if (!output.Contains("DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOrbitObjectFrameProbe_Changed, UObject*, Asset, AActor*, Target);") ||
            !output.Contains("UObject* SelectAsset(UObject* Source, UPARAM(ref) UObject*& Asset, UObject*& Previous);") ||
            !output.Contains("virtual UObject* SelectAsset_Implementation(UObject* Source, UObject*& Asset, UObject*& Previous)") ||
            !output.Contains("UObject* Lookup();") || !output.Contains("UObject* EchoAsset(UObject* Value)") ||
            !output.Contains("UObject* orbitArg0 = {};") || !output.Contains("UObject* orbitResult = {};") ||
            !output.Contains("UObject* orbitOut2 = {};"))
        {
            throw new InvalidDataException("Expected nullable UObject frames distinct from AActor references.");
        }
        Reject("Expected string", typeof(ARequiredObject));
        Reject("Expected string", typeof(ARequiredObjectResult));
    }
}

[UClass]
public sealed class AObjectFrameProbe : AActor
{
    [GeneratedBinding, UDelegate]
    public void Changed(UObject? asset, AActor? target)
    {
    }

    [UFunction]
    public UObject? EchoAsset(UObject? value)
    {
        return value;
    }

    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)]
    public UObject? Lookup()
    {
        return null;
    }

    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public UObject? SelectAsset(UObject? source, ref UObject? asset, out UObject? previous)
    {
        return SelectAsset_Implementation(source, ref asset, out previous);
    }

    private UObject? SelectAsset_Implementation(UObject? source, ref UObject? asset, out UObject? previous)
    {
        previous = asset;
        asset = source;
        return previous;
    }
}

[UClass]
public sealed class ARequiredObject : AActor
{
    [UFunction]
    public void Inspect(UObject value)
    {
    }
}

[UClass]
public sealed class ARequiredObjectResult : AActor
{
    [UFunction]
    public UObject Lookup()
    {
        throw new NotSupportedException();
    }
}

[UClass]
public sealed class AFrameProbe : AActor
{
    [GeneratedBinding, UDelegate]
    public void Changed(string label, int[] values, AActor? source)
    {
    }

    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public string Evaluate(string label, FVector offset, AActor? source, EProbeMode mode, ref int total, out int[] values)
    {
        return Evaluate_Implementation(label, offset, source, mode, ref total, out values);
    }

    private string Evaluate_Implementation(string label, FVector offset, AActor? source, EProbeMode mode, ref int total, out int[] values)
    {
        values = [total];
        return label;
    }

    [UFunction]
    public bool Inspect(float ratio, bool enabled)
    {
        return enabled && ratio > 0;
    }

    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)]
    public FVector Query()
    {
        return default;
    }

    [UFunction]
    public int Scalar(int count)
    {
        return count;
    }
}

[UClass]
public sealed class AInputReference : AActor
{
    [UFunction]
    public void Inspect(in FVector offset)
    {
    }
}

[UClass]
public sealed class ADelegateReference : AActor
{
    [GeneratedBinding, UDelegate]
    public void Changed(ref int total)
    {
    }
}

[UClass]
public sealed class ANameCollision : AActor
{
    [UFunction]
    public void Inspect(int points, int Points)
    {
    }
}

[UClass]
public sealed class ANullableText : AActor
{
    [UFunction]
    public void Inspect(string? label)
    {
    }
}

[UClass]
public sealed class AWrongDirection : AActor
{
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public void Evaluate(ref int total)
    {
    }

    private void Evaluate_Implementation(out int total)
    {
        total = 0;
    }
}

[UClass]
public sealed class AOversizedDelegate : AActor
{
    [GeneratedBinding, UDelegate]
    public void Changed(int a, int b, int c, int d, int e, int f, int g, int h, int i)
    {
    }
}

[UClass]
public sealed class AOversizedFunction : AActor
{
    [UFunction]
    public void Inspect(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, int m, int n, int o, int p, int q)
    {
    }
}
