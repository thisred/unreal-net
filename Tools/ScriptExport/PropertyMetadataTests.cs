#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyPropertyMetadata()
    {
        Type[] classes = [typeof(AMetadataParent), typeof(AMetadataChild), typeof(UMetadataState), typeof(UEditorLimits)];
        VerifyDynamicReferences(classes);
        string json = Manifest(classes);
        string header = Program.Generate(classes, report: false);
        var culture = CultureInfo.CurrentCulture;
        try
        {
            CultureInfo.CurrentCulture = CultureInfo.GetCultureInfo("fr-FR");
            if (Manifest(classes) != json || Program.Generate(classes, report: false) != header)
                throw new InvalidDataException("Numeric metadata must be culture invariant.");
        }
        finally { CultureInfo.CurrentCulture = culture; }
        using var document = JsonDocument.Parse(json);
        var actors = document.RootElement.GetProperty("actors");
        var parent = actors[1];
        var childFields = actors[0].GetProperty("fields");
        var instance = document.RootElement.GetProperty("objects")[0].GetProperty("fields")[0];
        var component = document.RootElement.GetProperty("components")[0].GetProperty("fields")[0];
        const string shape = "orbit-actor-v2/Orbit.ScriptExport.AMetadataParent" +
            "|read:float:Distance=1.0f|category:6:移动|范围值|toolTip:5:移动距离。|editCondition:8:bEnabled|clampMin:5:-1.25|clampMax:2:10" +
            "|read:bool:bEnabled=true";
        ulong schema = BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape)));
        if (parent.GetProperty("schema").GetString() != schema.ToString("X16") ||
            !header.Contains($"case -1: Out = 0x{schema:X16}ULL;") ||
            !header.Contains("""meta = (ClampMin = "-1.25", ClampMax = "10", EditCondition = "bEnabled", ToolTip = "移动距离。"), Category = "移动|范围值")""") ||
            !header.Contains("""meta = (EditCondition = "!bEnabled"), Category = "Orbit|AMetadataChild")""") ||
            !header.Contains("""VisibleInstanceOnly, BlueprintReadOnly, meta = (ToolTip = "Latest"), Category = "Stats")""") ||
            childFields[0].GetRawText() != parent.GetProperty("fields")[0].GetRawText() ||
            childFields[0].GetProperty("category").GetString() != "移动|范围值" ||
            childFields[0].GetProperty("toolTip").GetString() != "移动距离。" ||
            childFields[0].GetProperty("editCondition").GetString() != "bEnabled" ||
            childFields[0].GetProperty("clampMin").GetString() != "-1.25" ||
            childFields[0].GetProperty("clampMax").GetString() != "10" ||
            childFields[2].GetProperty("editCondition").GetString() != "!bEnabled" ||
            childFields[2].TryGetProperty("visibleInstanceOnly", out _) ||
            !instance.GetProperty("visibleInstanceOnly").GetBoolean() || !instance.GetProperty("live").GetBoolean() ||
            component.GetProperty("clampMin").GetString() != "0" || component.TryGetProperty("clampMax", out _))
            throw new InvalidDataException("Header, editor manifest and runtime metadata differ.");
        Reject("Invalid Category", typeof(ABadCategory));
        Reject("Invalid Category", typeof(AUnsafeCategory));
        Reject("Invalid ToolTip", typeof(ABadToolTip));
        Reject("Invalid ToolTip", typeof(AUnsafeToolTip));
        Reject("EditCondition requires", typeof(ANotBoolean));
        Reject("EditCondition requires", typeof(AUnsafeCondition));
        Reject("EditCondition requires", typeof(ASelfCondition));
        Reject("EditCondition cycle", typeof(ACyclicCondition));
        Reject("EditCondition requires", typeof(AVisibleCondition));
        Reject("Invalid ClampMin", typeof(AFractionalLimit));
        Reject("Invalid ClampMax", typeof(AInfiniteLimit));
        Reject("Invalid ClampMin", typeof(AVisibleLimit));
        Reject("requires a class property", typeof(FMetadataMember));
        Console.WriteLine("PASS  dynamic UProperty metadata, header parity, schema, inherited conditions and invalid declarations.");
    }
}

[UClass] public class AMetadataParent : AActor
{
    [UProperty(1f, Category = "移动|范围值", ClampMin = -1.25, ClampMax = 10, ToolTip = "移动距离。", EditCondition = nameof(Enabled))]
    public float Distance { get; private set; }
    [UProperty(true)] public bool Enabled { get; private set; }
}
[UClass] public sealed class AMetadataChild : AMetadataParent
{
    [GeneratedBinding, UProperty(3, BlueprintReadWrite = true, EditCondition = "!" + nameof(Enabled))]
    public int Amount { get; set; }
}
[UClass] public sealed class UMetadataState : UObject
{
    [GeneratedBinding, UProperty(VisibleInstanceOnly = true, Category = "Stats", ToolTip = "Latest")]
    public int[] Recent { get; set; } = [];
}
[UClass] public sealed class ABadCategory : AActor
{
    [UProperty(1, Category = "A||B")] public int Amount { get; set; }
}
[UClass] public sealed class AUnsafeCategory : AActor
{
    [UProperty(1, Category = "X\"), Transient")] public int Amount { get; set; }
}
[UClass] public sealed class ABadToolTip : AActor
{
    [UProperty(1, ToolTip = "A\nB")] public int Amount { get; set; }
}
[UClass] public sealed class AUnsafeToolTip : AActor
{
    [UProperty(1, ToolTip = "X\\")] public int Amount { get; set; }
}
[UClass] public sealed class ANotBoolean : AActor
{
    [UProperty(1, EditCondition = nameof(Count))] public int Amount { get; set; }
    [UProperty(1)] public int Count { get; set; }
}
[UClass] public sealed class AUnsafeCondition : AActor
{
    [UProperty(1, EditCondition = "Enabled || true")] public int Amount { get; set; }
    [UProperty(true)] public bool Enabled { get; set; }
}
[UClass] public sealed class ASelfCondition : AActor
{
    [UProperty(true, EditCondition = nameof(Enabled))] public bool Enabled { get; set; }
}
[UClass] public sealed class ACyclicCondition : AActor
{
    [UProperty(true, EditCondition = nameof(Right))] public bool Left { get; set; }
    [UProperty(true, EditCondition = "!Left")] public bool Right { get; set; }
}
[UClass] public sealed class AVisibleCondition : AActor
{
    [UProperty(true)] public bool Enabled { get; set; }
    [GeneratedBinding, UProperty(1, VisibleInstanceOnly = true, EditCondition = nameof(Enabled))] public int Amount { get; set; }
}
[UClass] public sealed class AFractionalLimit : AActor
{
    [UProperty(1, ClampMin = 0.25)] public int Amount { get; set; }
}
[UClass] public sealed class AInfiniteLimit : AActor
{
    [UProperty(1f, ClampMax = double.PositiveInfinity)] public float Amount { get; set; }
}
[UClass] public sealed class AVisibleLimit : AActor
{
    [GeneratedBinding, UProperty(1, VisibleInstanceOnly = true, ClampMin = 0)] public int Amount { get; set; }
}
[UStruct] public struct FMetadataMember
{
    [UProperty(Category = "State")] public int Amount { get; set; }
}
#endif
