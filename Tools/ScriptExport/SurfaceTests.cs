using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static class SurfaceTests
{
    internal static void Run()
    {
        string header = Program.Generate([typeof(ProbeScript), typeof(AProbeActor), typeof(EmptyScript)]);
        if (header != Program.Generate([typeof(EmptyScript), typeof(ProbeScript), typeof(AProbeActor)]) ||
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
        Reject("Expected int", typeof(WrongSignatureScript));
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
        Console.WriteLine("PASS  deterministic Actor and component export, invalid properties, signatures, duplicates and missing markers.");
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
    public int Add(float points)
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
