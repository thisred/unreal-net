#if !ORBIT_STANDALONE
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyInterfaces()
    {
        Type[] scripts = [typeof(IChargeContract), typeof(IAdvancedCharge), typeof(IResetContract), typeof(AChargeStation),
            typeof(AChargeStationChild), typeof(UResetLogic), typeof(UResetService), typeof(AInterfacePicker)];
        if (!Program.SelectScripts([.. scripts, typeof(IDisposable)]).ToHashSet().SetEquals(scripts))
            throw new InvalidDataException("Missing or extraneous native interfaces.");
        VerifyDynamicReferences(typeof(IResetContract), typeof(UResetService), typeof(UResetLogic));
        VerifyNativeReferences([typeof(IResetContract), typeof(AInterfacePin), typeof(UResetService)]);
        VerifyNativeReferences(scripts, [typeof(ITargetReader), typeof(ARefTarget)]);
        VerifyReferenceGroups([.. scripts, typeof(AChargeObserver)], scripts);
        string header = Program.Generate(scripts, report: false);
        foreach (var fragment in new[]
        {
            "#include \"UObject/Interface.h\"", "#include \"UObject/ScriptInterface.h\"",
            "UINTERFACE(BlueprintType, Blueprintable)\nclass ORBITBRIDGE_API UChargeContract : public UInterface",
            "class ORBITBRIDGE_API IChargeContract\n", "class ORBITBRIDGE_API UAdvancedCharge : public UChargeContract",
            "class ORBITBRIDGE_API IAdvancedCharge : public IChargeContract",
            "UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = \"Orbit|IChargeContract\")\n    int32 Charge(int32 Units);",
            "AChargeStation : public AOrbitManagedActor, public IAdvancedCharge, public IResetContract",
            "AChargeStationChild : public AChargeStation\n", "UResetService : public UOrbitManagedObject, public IResetContract",
            "UResetLogic : public UOrbitScriptComponent, public IResetContract",
            "virtual int32 Charge_Implementation(int32 Points) override", "return CallScriptFunction(0, Points);",
            "virtual FString Echo_Implementation(const FString& Value) override", "CallScriptFrame(",
            "UChargeContract::StaticClass()->FindFunctionByName(TEXT(\"Inspect\"), EIncludeSuperFlag::ExcludeSuper)",
            "FindFProperty<FProperty>(orbitFunction, TEXT(\"Entries\")), &Source",
            "TScriptInterface<IChargeContract> Target;",
            "FOrbitScriptBuffer::TransferInterface(FOrbitScriptBuffer::FindDeclaredProperty(StaticClass(), TEXT(\"Target\")), &this->Target, Kind, Data, Count, bWrite)"
        })
            if (!header.Contains(fragment)) throw new InvalidDataException($"Missing UE interface fragment: {fragment}");
        if (header != Program.Generate(scripts.Reverse().ToArray(), report: false) ||
            header.IndexOf("UChargeContract :", StringComparison.Ordinal) > header.IndexOf("UAdvancedCharge :", StringComparison.Ordinal) ||
            header.Split(" Charge_Implementation(").Length != 2 || header.Split(" Charge(").Length != 2)
            throw new InvalidDataException("Non-deterministic or duplicate interface declarations.");
        var derived = new ScriptSurface(typeof(AChargeStationChild));
        var holder = new ScriptSurface(typeof(AInterfacePicker));
        if (derived.DeclaredInterfaces.Count != 0 || derived.InheritedFunctionCount != 5 ||
            derived.InterfaceMethods[nameof(IChargeContract.Charge)].DeclaringType != typeof(IChargeContract) ||
            !holder.InterfaceReferences.SetEquals([typeof(IChargeContract)]) ||
            !holder.Properties.Single().Buffered || holder.ObjectReferences.Count != 0 ||
            !default(TScriptInterface<IResetContract>).IsNull || new TScriptInterface<IResetContract>(null).Get() != null ||
            new TScriptInterface<IResetContract>(new UResetLogic()).Get() != null)
            throw new InvalidDataException("Incorrect native interface inheritance, identity or detached target.");
        Reject("not included in this export", typeof(AInterfacePicker));
        Reject("not included in this export", typeof(IAdvancedCharge));
        Reject("not included in this export", typeof(UResetLogic));
        Reject("not included in this export", typeof(ITargetReader));
        Reject("public [UFunction] implementation", typeof(AUnreflectedReset));
        Reject("public [UFunction] implementation", typeof(AExplicitReset));
        Reject("Duplicate native interface method", typeof(ADuplicateReset));
        Reject("Overloaded or conflicting", typeof(AOverloadedReset));
        Reject("Overloaded or conflicting", typeof(AConflictingReset));
        Reject("Invalid or duplicate UE member name", typeof(IOverloadContract));
        Reject("public abstract [UFunction]", typeof(IUnsupportedContract));
        Reject("requires a [UInterface]", typeof(AWrongInterfacePicker));
        Reject("not included in this export", typeof(AInterfacePin));
        string pins = Program.Generate([typeof(IResetContract), typeof(AInterfacePin)], report: false);
        if (!pins.Contains("TScriptInterface<IResetContract> GetPower(", StringComparison.Ordinal) ||
            !pins.Contains("orbitFrame.Get(16, orbitResult)", StringComparison.Ordinal))
            throw new InvalidDataException("Missing interface result or return frame slot.");
        Reject("Duplicate generated UE class", typeof(IResetContract), typeof(AResetContract));
        try
        {
            _ = new TScriptInterface<IResetContract>(new PlainReset());
            throw new InvalidDataException("Accepted an interface object with no UE identity.");
        }
        catch (ArgumentException) { }
        Console.WriteLine("PASS  native interfaces, inherited overrides, typed interface properties, container dispatch and conflicts.");
    }
}

[UInterface] public interface IChargeContract
{
    [UFunction] int Charge(int units);
    [UFunction] string Echo(string text);
    [UFunction] int Inspect(Dictionary<FName, int> entries);
}
[UInterface] public interface IAdvancedCharge : IChargeContract { [UFunction] bool IsReady(); }
[UInterface] public interface IResetContract { [UFunction] void ResetPower(); }
[UInterface] public interface ITargetReader { [UFunction] ARefTarget? ReadTarget(); }

[UClass] public class AChargeStation : AActor, IAdvancedCharge, IResetContract
{
    [UFunction] public virtual int Charge(int points) => points;
    [UFunction] public string Echo(string value) => value;
    [UFunction] public int Inspect(Dictionary<FName, int> source) => source.Count;
    [UFunction] public bool IsReady() => true;
    [UFunction] public void ResetPower() { }
}
[UClass] public sealed class AChargeStationChild : AChargeStation { public override int Charge(int points) => points * 2; }
[UClass] public sealed class UResetLogic : UActorComponent, IResetContract { [UFunction] public void ResetPower() { } }
[UClass] public sealed class UResetService : UObject, IResetContract { [UFunction] public void ResetPower() { } }
[UClass] public sealed class AInterfacePicker : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TScriptInterface<IChargeContract> Target { get; set; }
}
[UClass] public sealed class AChargeObserver : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public AChargeStation? Station { get; set; }
}

internal sealed class PlainReset : IResetContract { public void ResetPower() { } }
[UClass] public sealed class AUnreflectedReset : AActor, IResetContract { public void ResetPower() { } }
[UClass] public sealed class AExplicitReset : AActor, IResetContract { void IResetContract.ResetPower() { } }
[UInterface] public interface IOtherReset { [UFunction] void ResetPower(); }
[UClass] public sealed class ADuplicateReset : AActor, IResetContract, IOtherReset { [UFunction] public void ResetPower() { } }
[UClass] public sealed class AOverloadedReset : AActor, IResetContract
{
    [UFunction] public void ResetPower() { }
    public void ResetPower(int value) { }
}
[UClass] public sealed class AConflictingReset : AActor, IResetContract
{
    [UFunction] public void ResetPower() { }
    public void ResetPower_Implementation() { }
}
[UInterface] public interface IOverloadContract { [UFunction] void Reset(int units); [UFunction] void Reset(); }
[UInterface] public interface IUnsupportedContract { [UFunction] int DefaultAction() => 1; }
[UClass] public sealed class AWrongInterfacePicker : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TScriptInterface<IDisposable> Target { get; set; }
}
[UClass] public sealed class AInterfacePin : AActor { [UFunction] public TScriptInterface<IResetContract> GetPower() => default; }
[UClass] public sealed class AResetContract : AActor { }
#endif
