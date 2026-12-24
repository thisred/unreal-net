using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    internal static void Run()
    {
        string bootstrap = Program.Generate([]);
        if (bootstrap.Contains("OrbitScriptTypes.generated.h") || bootstrap.Contains("UCLASS(") ||
            !bootstrap.Contains("inline UClass* OrbitFindManagedActorClass("))
        {
            throw new InvalidDataException("An empty project needs the actor resolver without a UHT-generated include.");
        }
        string header = Program.Generate([typeof(ProbeScript), typeof(AProbeActor), typeof(EmptyScript)]);
        if (header != Program.Generate([typeof(EmptyScript), typeof(ProbeScript), typeof(AProbeActor)]) ||
            !header.Contains("#include \"OrbitScriptTypes.generated.h\"") ||
            !header.Contains("UOrbitEmptyScriptComponent") ||
            !header.Contains("float Factor = 1.25f;") ||
            !header.Contains("int32 Add(int32 Points)") ||
            !header.Contains("return CallScriptFunction(0, Points);") ||
            !header.Contains("return CallScriptFunction(1, 0);"))
        {
            throw new InvalidDataException("Unstable or unexpected script component output.");
        }

        if (!header.Contains("UCLASS(Blueprintable, BlueprintType)\nclass ORBITBRIDGE_API AProbeActor : public AOrbitManagedActor") ||
            !header.Contains("SetScriptType(TEXT(\"Orbit.ScriptExport.AProbeActor\"));") ||
            !header.Contains("int32 Strength = 42;") ||
            !header.Contains("int32 Strike(int32 Damage)") ||
            !header.Contains("return CallScriptFunction(0, Damage);") ||
            !header.Contains("return AProbeActor::StaticClass();") ||
            header.Contains("return UOrbitProbeScriptComponent::StaticClass();"))
        {
            throw new InvalidDataException("Expected a Blueprintable Actor with its own properties, functions and class lookup.");
        }

        Reject("mismatched default", typeof(WrongDefaultScript));
        Reject("readable and writable", typeof(ReadOnlyScript));
        Reject("Unsupported Blueprint argument", typeof(WrongSignatureScript));
        Reject("Invalid Blueprint parameter", typeof(ReservedParameterScript));
        Reject("duplicate UE member", typeof(DuplicateMemberScript));
        Reject("Duplicate generated UE class", typeof(ProbeScript), typeof(ProbeScript));
        Reject("Duplicate generated UE class", typeof(ProbeScript), typeof(AOrbitProbeScriptComponent));
        Reject("Missing [OrbitScript]", typeof(UnmarkedScript));
        Reject("Missing [UClass]", typeof(AUnmarkedActor));
        Reject("A-prefixed", typeof(MissingPrefix));
        Reject("A-prefixed", typeof(AWrongBase));
        Reject("duplicate UE member", typeof(AReservedMember));
        VerifyEvents();
        VerifyBufferAndDelegateExports();
        VerifyFunctionFrames();
        VerifyEditorFunctions();
        VerifyStructProperties();
        VerifyDefaultComponents();
        VerifyPlayerClasses();
        VerifyActorDefaults();
        VerifyScenePreview();
        VerifyModuleExport();
        Console.WriteLine("PASS  deterministic Actor and component export, invalid properties, signatures, duplicates and missing markers.");
    }

    private static void VerifyModuleExport()
    {
        // The test assembly contains intentionally invalid scripts. Only export the valid probes.
        string game = typeof(Game.AMonster).Assembly.Location;
        string probes = typeof(APreviewProbe).Assembly.Location;
        Type[] Load(string first, string second)
        {
            var all = Program.LoadTypes([first, second]);
            var selected = all.Where(t => t.FullName == typeof(Game.AMonster).FullName ||
                t.FullName == typeof(APreviewProbe).FullName).ToArray();
            return Program.SelectScripts(selected);
        }

        var scripts = Load(game, probes);
        string header = Program.Generate(scripts, report: false);
        if (scripts.Length != 2 || header != Program.Generate(Load(probes, game), report: false) ||
            !header.Contains("AMonster::StaticClass()") || !header.Contains("APreviewProbe::StaticClass()") ||
            PreviewExport.Collect(scripts).Values.Single().Name != "Beacon")
            throw new InvalidDataException("Aggregated reflection and preview export lost a script or depended on DLL order.");

        static void RejectModule(Action run, string diagnostic)
        {
            try { run(); }
            catch (InvalidDataException error) when (error.Message.Contains(diagnostic, StringComparison.Ordinal)) { return; }
            throw new InvalidDataException($"Expected module diagnostic '{diagnostic}'.");
        }
        RejectModule(() => Program.LoadTypes([game, game]), "Duplicate or reserved assembly");
        RejectModule(() => Program.LoadTypes([game, typeof(AActor).Assembly.Location]), "Duplicate or reserved assembly");
        RejectModule(() => Program.SelectScripts([.. scripts, typeof(Game.AMonster)]), "Ambiguous managed script");
        Console.WriteLine("PASS  multi-assembly reflection, shared type identity, order independence and ambiguous routes.");
    }

    private static void VerifyEditorFunctions()
    {
        Type[] native = [typeof(Game.AMonster)];
        Type[] scripts = [.. native, typeof(AEditorCalls), typeof(AEditorFields), typeof(AEditorWithFrame),
            typeof(AEditorWithDelegate), typeof(AEditorWithArray), typeof(AEditorWithEnum), typeof(EProbeMode),
            typeof(AEditorWithObject)];
        var editor = new EditorSchema();
        Program.Generate(scripts, editor, report: false);
        string header = Program.Generate(native, report: false);
        string hash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(header)));
        using var document = JsonDocument.Parse(editor.Serialize(scripts));
        var actors = document.RootElement.GetProperty("actors");
        if (document.RootElement.GetProperty("staticHash").GetString() != hash || actors.GetArrayLength() != 7 ||
            actors[0].GetProperty("nativeName").GetString() != nameof(AEditorCalls) ||
            actors[2].GetProperty("functions")[0].GetProperty("result").GetString() != "TArray<int32>" ||
            actors[3].GetProperty("functions")[0].GetProperty("kind").GetString() != "Delegate" ||
            actors[3].GetProperty("functions")[0].GetProperty("parameters")[0].GetProperty("type").GetString() != "int32" ||
            actors[4].GetProperty("enums")[0].GetProperty("entries")[1].GetProperty("value").GetInt32() != 7 ||
            actors[4].GetProperty("functions")[0].GetProperty("parameters")[0].GetProperty("type").GetString() != "EProbeMode" ||
            actors[5].GetProperty("nativeName").GetString() != nameof(AEditorWithFrame) ||
            actors[6].GetProperty("functions")[0].GetProperty("parameters")[0].GetProperty("type").GetString() != "AActor*" ||
            actors[6].GetProperty("functions")[1].GetProperty("result").GetString() != "UObject*")
        {
            throw new InvalidDataException("Invalid dynamic object, enum, array or delegate description or native hash.");
        }

        const string scalar = """[{"name":"Apply","kind":"Callable","argument":"Points","returnsInt":true},""" +
            """{"name":"Notify","kind":"BlueprintImplementableEvent","argument":"Count","returnsInt":false},""" +
            """{"name":"Query","kind":"BlueprintNativeEvent","argument":"","returnsInt":true},""" +
            """{"name":"ResetScore","kind":"Callable","argument":"","returnsInt":false}]""";
        if (actors[0].GetProperty("functions").GetRawText() != scalar)
        {
            throw new InvalidDataException("Scalar functions must retain their previous editor manifest bytes.");
        }

        string schema = new ScriptSurface(typeof(AEditorFields)).Schema.ToString("X16");
        string legacy = $$"""{"managedName":"Orbit.ScriptExport.AEditorFields","nativeName":"AEditorFields","schema":"{{schema}}","fields":[{"name":"Points","kind":"int32","defaultValue":"42","live":false}]}""";
        if (actors[1].GetRawText() != legacy)
        {
            throw new InvalidDataException("Property-only Actors must retain their previous editor manifest bytes.");
        }
        VerifyEditorFrames(actors[5].GetProperty("functions"));
        Console.WriteLine("PASS  mixed editor function slots, native exclusions and previous manifest compatibility.");
    }

    private static void VerifyEditorFrames(JsonElement functions)
    {
        var methods = functions.EnumerateArray().Select(method =>
            (method.GetProperty("name").GetString(), method.GetProperty("kind").GetString(),
                method.TryGetProperty("result", out var result) ? result.GetString() : null));
        if (!methods.SequenceEqual([
            ("Add", "Callable", "int32"),
            ("CanContinue", "Callable", "bool"),
            ("Current", "BlueprintImplementableEvent", "FVector"),
            ("Describe", "BlueprintNativeEvent", "FString"),
            ("Increment", "Callable", null),
            ("Measure", "Callable", "float"),
            ("ResetValues", "Callable", "void")]) ||
            functions[0].GetProperty("parameters").GetArrayLength() != 2 ||
            functions[1].GetProperty("parameters")[0].GetProperty("direction").GetString() != "ref" ||
            functions[2].GetProperty("parameters").GetArrayLength() != 0 ||
            functions[4].GetProperty("argument").GetString() != "Count" ||
            functions[5].GetProperty("parameters").GetArrayLength() != 16 ||
            functions[6].GetProperty("parameters")[0].GetProperty("direction").GetString() != "out")
        {
            throw new InvalidDataException("Unexpected scalar/frame slot order, result or parameter list.");
        }

        var parameters = functions[3].GetProperty("parameters").EnumerateArray().Select(parameter =>
            (parameter.GetProperty("name").GetString(), parameter.GetProperty("type").GetString(),
                parameter.GetProperty("direction").GetString()));
        if (!parameters.SequenceEqual([
            ("Target", "FVector", "in"),
            ("Weight", "float", "in"),
            ("Active", "bool", "ref"),
            ("Message", "FString", "out"),
            ("Amount", "int32", "in")]))
        {
            throw new InvalidDataException("Editor function parameters must match the declared signature in order.");
        }
    }

    private static void VerifyBufferAndDelegateExports()
    {
        var surface = new ScriptSurface(typeof(ABufferProbe));
        string output = Program.Generate([typeof(ABufferProbe), typeof(EProbeMode)]);
        if (output != Program.Generate([typeof(ABufferProbe)]) ||
            !output.Contains("UENUM(BlueprintType)\nenum class EProbeMode : uint8\n{\n    Idle = 0,\n    Active = 7,") ||
            !output.Contains("FString Label;") || !output.Contains("FVector Waypoint = FVector::ZeroVector;") ||
            !output.Contains("TArray<int32> Loot;") || !output.Contains("TObjectPtr<AActor> Ally = nullptr;") ||
            !output.Contains("EProbeMode Mode = EProbeMode::Idle;") ||
            !output.Contains("DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOrbitBufferProbe_Changed, int32, Total);") ||
            !output.Contains("DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOrbitBufferProbe_Finished);") ||
            !output.Contains("UPROPERTY(BlueprintAssignable,") || output.Contains("UFUNCTION(") ||
            !output.Contains("this->Changed.Broadcast(Argument);") || !output.Contains("this->Finished.Broadcast();") ||
            surface.EventSlots.Count != 2 || surface.LiveSlots.Count != 5 || output.Contains("WriteScriptValue("))
        {
            throw new InvalidDataException("Unexpected property or multicast delegate output.");
        }
        foreach (var (property, slot) in surface.LiveSlots)
        {
            string route = $"case {slot}:\n";
            if (property == nameof(ABufferProbe.Loot))
            {
                route += "            if (Kind == 15) return FOrbitScriptBuffer::TransferElement(FOrbitScriptBuffer::FindDeclaredProperty(StaticClass(), TEXT(\"Loot\")), &this->Loot, Data, Count, bWrite);\n";
            }
            if (!output.Contains(route + $"            return FOrbitScriptBuffer::Transfer(this->{property}, Kind, Data, Count, bWrite);"))
            {
                throw new InvalidDataException($"Missing buffer route for {property}.");
            }
        }
        Reject("zero value", typeof(ENoZero));
        Reject("duplicate UE enum entry", typeof(EAlias));
        Reject("duplicate UE enum entry", typeof(EReserved));
        Reject("duplicate UE enum entry", typeof(EOverflow));
        Reject("duplicate UE enum entry", typeof(ECase));
        Reject("duplicate UE enum entry", typeof(EKeyword));
        Reject("E-prefixed", typeof(EReserved__Name));
        Reject("E-prefixed", typeof(WrongPrefix));
        Reject("byte storage", typeof(EInt32));
        Reject("public [UEnum]", typeof(EUnmarked));
        Reject("mismatched default", typeof(ABufferSnapshot));
        Reject("exactly one property attribute", typeof(ADuplicateProperty));
        Reject("void multicast delegate", typeof(AReturningDelegate));
        Reject("void multicast delegate", typeof(AEventDelegate));
        Reject("exactly one", typeof(ADuplicateDelegate));
        Console.WriteLine("PASS  typed live properties, enum validation and dynamic multicast delegates.");
    }

    private static void VerifyEvents()
    {
        var surface = new ScriptSurface(typeof(Game.AMonster));
        string output = Program.Generate([typeof(Game.AMonster)]);
        if (!surface.OverridesDamage || !surface.LiveSlots.ContainsKey(nameof(Game.AMonster.Health)) ||
            surface.LiveSlots.ContainsKey(nameof(Game.AMonster.MaxHealth)) ||
            !output.Contains("UFUNCTION(BlueprintCallable, BlueprintNativeEvent,") ||
            !output.Contains("virtual int32 ComputeDamage_Implementation(int32 Damage)") ||
            !output.Contains("UFUNCTION(BlueprintCallable, BlueprintImplementableEvent,") ||
            !output.Contains("void OnHealthChanged(int32 Remaining);") ||
            output.Contains("OnHealthChanged_Implementation") ||
            !output.Contains("return DispatchManagedDamage(") ||
            !output.Contains("Out = ComputeDamage(Argument);") ||
            !output.Contains("OnHealthChanged(Argument);"))
        {
            throw new InvalidDataException("Incomplete generated Actor property, event or virtual dispatch.");
        }
        Reject("generated public partial", typeof(ASnapshotAsLive));
        Reject("Conflicting Blueprint event", typeof(AConflictingEvents));
        Reject("partial methods", typeof(AOrdinaryEvent));
        Reject("Missing or invalid", typeof(ANoDefault));
        Reject("Missing or invalid", typeof(AWideningDefault));
    }

    private static void Reject(string expected, params Type[] types)
    {
        try
        {
            Program.Generate(types);
        }
        catch (InvalidDataException error) when (error.Message.Contains(expected, StringComparison.Ordinal))
        {
            return;
        }
        throw new InvalidDataException($"Accepted {types[0].Name} despite expected diagnostic '{expected}'.");
    }
}

[UClass]
public sealed class AEditorCalls : AActor
{
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public int Query()
    {
        return Query_Implementation();
    }

    private int Query_Implementation()
    {
        return 42;
    }

    [UFunction]
    public void ResetScore()
    {
    }

    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)]
    public void Notify(int count)
    {
    }

    [UFunction]
    public int Apply(int points)
    {
        return points;
    }
}

[UClass]
public sealed class AEditorFields : AActor
{
    [UProperty(42)]
    public int Points { get; private set; }
}

[UClass]
public sealed class AEditorWithDelegate : AActor
{
    [GeneratedBinding, UDelegate]
    public void Changed(int count)
    {
    }
}

[UClass]
public sealed class AEditorWithFrame : AActor
{
    [UFunction]
    public int Add(int a, int b)
    {
        return a + b;
    }

    [UFunction]
    public bool CanContinue(ref int count)
    {
        return count > 0;
    }

    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)]
    public FVector Current()
    {
        return default;
    }

    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public string Describe(FVector target, float weight, ref bool active, out string message, int amount)
    {
        return Describe_Implementation(target, weight, ref active, out message, amount);
    }

    private string Describe_Implementation(FVector target, float weight, ref bool active, out string message, int amount)
    {
        message = "";
        return message;
    }

    [UFunction]
    public int Increment(int count)
    {
        return count + 1;
    }

    [UFunction]
    public float Measure(float a, int b, int c, int d, int e, int f, int g, int h,
        int i, int j, int k, int l, int m, int n, int o, int p)
    {
        return a;
    }

    [UFunction]
    public void ResetValues(out float total)
    {
        total = 0;
    }
}

[UClass]
public sealed class AEditorWithArray : AActor
{
    [UFunction]
    public int[] ReadItems()
    {
        return [];
    }
}

[UClass]
public sealed class AEditorWithEnum : AActor
{
    [UFunction]
    public void UpdateMode(ref EProbeMode mode)
    {
    }
}

[UClass]
public sealed class AEditorWithObject : AActor
{
    [UFunction]
    public void AttachTarget(AActor? target)
    {
    }

    [UFunction]
    public UObject? EchoObject(UObject? item)
    {
        return item;
    }
}

[UEnum]
public enum EProbeMode : byte
{
    Active = 7,
    Idle = 0
}

[UEnum]
public enum ENoZero : byte { Active = 1 }

[UEnum]
public enum EAlias : byte { Idle = 0, Waiting = 0 }

[UEnum]
public enum EReserved : byte { Idle, Mode_MAX }

[UEnum]
public enum EOverflow : byte { Idle, Active = 255 }

[UEnum]
public enum ECase : byte { Idle, IDLE }

[UEnum]
public enum EKeyword : byte { @class }

[UEnum]
public enum EReserved__Name : byte { Idle }

[UEnum]
public enum WrongPrefix : byte { Idle }

[UEnum]
public enum EInt32 { Idle }

public enum EUnmarked : byte { Idle }

[UClass]
public sealed class ABufferProbe : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public string Label { get; set; } = "";

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public FVector Waypoint { get; set; }

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public int[] Loot { get; set; } = [];

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public AActor? Ally { get; set; }

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public EProbeMode Mode { get; set; }

    [GeneratedBinding, UDelegate]
    public void Changed(int total)
    {
    }

    [GeneratedBinding, UDelegate]
    public void Finished()
    {
    }
}

[UClass]
public sealed class ABufferSnapshot : AActor
{
    [UProperty]
    public int[] Values { get; set; } = [];
}

[UClass]
public sealed class ADuplicateProperty : AActor
{
    [UProperty(0), OrbitProperty(0)]
    public int Amount { get; set; }
}

[UClass]
public sealed class AReturningDelegate : AActor
{
    [GeneratedBinding, UDelegate]
    public int Changed()
    {
        return 0;
    }
}

[UClass]
public sealed class AEventDelegate : AActor
{
    [GeneratedBinding, UDelegate(BlueprintNativeEvent = true)]
    public void Changed()
    {
    }
}

[UClass]
public sealed class ADuplicateDelegate : AActor
{
    [GeneratedBinding, UDelegate, UFunction]
    public void Changed()
    {
    }
}

[UClass]
public sealed class AProbeActor : AActor
{
    [UProperty(42)]
    public int Strength { get; private set; }

    [UFunction]
    public int Strike(int damage)
    {
        return Strength - damage;
    }
}

[UClass]
public sealed class ASnapshotAsLive : AActor
{
    [UProperty(0, BlueprintReadWrite = true)]
    public int Value { get; set; }
}

[UClass]
public sealed class AConflictingEvents : AActor
{
    [UFunction(BlueprintNativeEvent = true, BlueprintImplementableEvent = true)]
    public void Notify()
    {
    }
}

[UClass]
public sealed class AOrdinaryEvent : AActor
{
    [UFunction(BlueprintNativeEvent = true)]
    public void Notify()
    {
    }
}

[UClass]
public sealed class ANoDefault : AActor
{
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public void Notify()
    {
    }
}

[UClass]
public sealed class AWideningDefault : AActor
{
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public void Notify(int value)
    {
    }

    private void Notify_Implementation(long value)
    {
    }
}

[UClass]
public sealed class AOrbitProbeScriptComponent : AActor
{
}

public sealed class AUnmarkedActor : AActor
{
}

[UClass]
public sealed class MissingPrefix : AActor
{
}

[UClass]
public sealed class AWrongBase : ActorScript<int>
{
}

[UClass]
public sealed class AReservedMember : AActor
{
    [UProperty(1)]
    public int ScriptBridge { get; private set; }
}

[OrbitScript]
public sealed class EmptyScript : ActorScript<int>
{
}

[OrbitScript]
public sealed class ProbeScript : ActorScript<int>
{
    [OrbitProperty(1.25f)]
    public float Factor { get; private set; }

    [OrbitFunction]
    public int Query()
    {
        return State;
    }

    [OrbitFunction]
    public int Add(int points)
    {
        return State + points;
    }
}

[OrbitScript]
public sealed class WrongDefaultScript : ActorScript<int>
{
    [OrbitProperty(1)]
    public float Factor { get; private set; }
}

[OrbitScript]
public sealed class ReadOnlyScript : ActorScript<int>
{
    [OrbitProperty(1)]
    public int Limit { get; }
}

[OrbitScript]
public sealed class WrongSignatureScript : ActorScript<int>
{
    [OrbitFunction]
    public int Add(double points)
    {
        return (int)points;
    }
}

[OrbitScript]
public sealed class ReservedParameterScript : ActorScript<int>
{
    [OrbitFunction]
    public int Add(int returnValue)
    {
        return returnValue;
    }
}

[OrbitScript]
public sealed class DuplicateMemberScript : ActorScript<int>
{
    [OrbitProperty(true)]
    public bool Active { get; private set; }

    [OrbitProperty(1)]
    public int BActive { get; private set; }
}

public sealed class UnmarkedScript : ActorScript<int>
{
    [OrbitProperty(1)]
    public int Limit { get; private set; }
}
