#if !ORBIT_STANDALONE
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyBoundComponents()
    {
        Type[] types = [typeof(ABoundVehicle), typeof(ABoundVehicleChild)];
        VerifyNativeReferences(types);
        string header = Program.Generate(types, report: false);
        var surface = new ScriptSurface(types[1]);
        if (!header.Contains("OrbitBoundComponents=\"Camera:/Script/Engine.CameraComponent|?Hitch:/Script/Engine.PhysicsHandleComponent\"") ||
            header.Contains("CreateDefaultSubobject") || header.Contains("TObjectPtr<UCameraComponent>") ||
            surface.Components.Count != 0 || surface.Properties.Count != 0 || surface.BoundComponents.Count != 2)
            throw new InvalidDataException("Component requirements must be inherited without creating component, field or slot aliases.");
        Reject("Use [BindComponent] alone", typeof(UBoundOnObject));
        Reject("Use [BindComponent] alone", typeof(ABoundMixed));
        Reject("Unsupported [BindComponent]", typeof(ABoundNonComponent));
        Reject("public get-only partial [BindComponent]", typeof(ABoundNotGenerated));
        Reject("Optional = true", typeof(ABoundNotNullable));
        Reject("duplicate [BindComponent]", typeof(ABoundVehicle), typeof(ABoundVehicleDuplicate));
        Reject("Invalid or duplicate [BindComponent]", typeof(ABoundBadName));
        Console.WriteLine("PASS  inherited named components, optional handles, type, metadata and name validation.");
        VerifyOwnerConstraints();
    }

    private static void VerifyOwnerConstraints()
    {
        Type[] types = [typeof(ACallHost), typeof(ACallHostChild), typeof(UCheckedPart), typeof(UInheritedPart),
            typeof(UNarrowPart), typeof(UHostSocket), typeof(UCheckedCalls)];
        VerifyNativeReferences(types);
        string header = Program.Generate(types, report: false);
        var inherited = new ScriptSurface(typeof(UInheritedPart));
        if (header != Program.Generate(types.Reverse(), report: false) ||
            inherited.RequiredOwner != typeof(ACallHost) || !inherited.ObjectReferences.Contains(typeof(ACallHost)) ||
            !header.Contains("UInheritedPart::OrbitRequiredOwner() const { return ACallHost::StaticClass(); }") ||
            !header.Contains("UNarrowPart::OrbitRequiredOwner() const { return ACallHostChild::StaticClass(); }") ||
            !header.Contains("UHostSocket::OrbitRequiredOwner() const { return ACallHost::StaticClass(); }") ||
            !header.Contains("CreateDefaultSubobject<UInheritedPart>"))
            throw new InvalidDataException("Owner constraint inheritance, narrowing or native declarations were lost.");
        if (inherited.Functions.Count != 2 ||
            !header.Contains("int32 Advance()\n    {\n        return CallScriptFunction(0, 0);") ||
            !header.Contains("int32 AdvanceWithStatus(bool& bCallSucceeded)") ||
            !header.Contains("bCallSucceeded = FOrbitCallFrame::TryInvoke([&] { orbitCheckedResult = this->Advance(); });") ||
            !header.Contains("void CompleteWithStatus(bool& bCallSucceeded)") ||
            !header.Contains("FOrbitCallFrame::TryInvoke([&] { this->Complete(); });") ||
            !header.Contains("bool TransferWithStatus(UPARAM(ref) int32& Count, float& Value, bool& bCallSucceeded)") ||
            !header.Contains("orbitCheckedResult = this->Transfer(Count, Value);") ||
            header.Contains("UnchangedWithStatus"))
            throw new InvalidDataException("Checked calls must share the original scalar and frame slots and retain unchecked APIs.");
        Reject("is not included in this export", typeof(UCheckedPart));
        Reject("[RequiresOwner] requires", typeof(AIllegalOwner));
        Reject("[RequiresOwner] requires", typeof(UNativeOwner));
        Reject("must preserve or narrow", typeof(UWiderPart));
        Reject("violates [RequiresOwner]", typeof(AWrongHost));
        Reject("duplicate UE member name", typeof(UStatusConflict));
        Reject("duplicate UE member name", typeof(UInheritedStatusConflict));
        Reject("Invalid Blueprint parameter", typeof(UStatusPinConflict));
        Reject("ExposeCallStatus requires", typeof(UStatusEvent));
        Console.WriteLine("PASS  required component owners, default subobjects and checked scalar, void and frame call wrappers.");
    }
}

[UClass, ActorDefaults(BlueprintRoot = true)]
public class ABoundVehicle : APawn
{
    [GeneratedBinding, BindComponent(Name = "Camera")] public UCameraComponent Lens => null!;
}
[UClass] public sealed class ABoundVehicleChild : ABoundVehicle
{
    [GeneratedBinding, BindComponent(Optional = true)] public UPhysicsHandleComponent? Hitch => null;
}
[UClass] public sealed class ABoundVehicleDuplicate : ABoundVehicle
{
    [GeneratedBinding, BindComponent(Name = "camera")] public UCameraComponent Other => null!;
}
[UClass] public sealed class UBoundOnObject : UObject
{
    [GeneratedBinding, BindComponent] public UCameraComponent Lens => null!;
}
[UClass] public sealed class ABoundMixed : AActor
{
    [GeneratedBinding, BindComponent, DefaultComponent] public UCameraComponent Lens => null!;
}
[UClass] public sealed class ABoundNonComponent : AActor
{
    [GeneratedBinding, BindComponent] public string Lens => "";
}
[UClass] public sealed class ABoundNotGenerated : AActor
{
    [BindComponent] public UCameraComponent Lens => null!;
}
[UClass] public sealed class ABoundNotNullable : AActor
{
    [GeneratedBinding, BindComponent(Optional = true)] public UCameraComponent Lens => null!;
}
[UClass] public sealed class ABoundBadName : AActor
{
    [GeneratedBinding, BindComponent(Name = "Lens|Bad")] public UCameraComponent Lens => null!;
}

[UClass] public class ACallHost : AActor
{
    [DefaultComponent] public UInheritedPart Part { get; private set; } = null!;
}
[UClass] public sealed class ACallHostChild : ACallHost;
[UClass, RequiresOwner(typeof(ACallHost))] public class UCheckedPart : UActorComponent
{
    [UFunction(ExposeCallStatus = true)] public int Advance() => 0;
    [UFunction(ExposeCallStatus = true)] public void Complete() { }
}
[UClass] public sealed class UInheritedPart : UCheckedPart;
[UClass, RequiresOwner(typeof(ACallHostChild))] public class UNarrowPart : UCheckedPart;
[UClass, RequiresOwner(typeof(ACallHost))] public sealed class UHostSocket : USceneComponent;
[UClass, RequiresOwner(typeof(ACallHost))] public sealed class AIllegalOwner : AActor;
[UClass, RequiresOwner(typeof(AActor))] public sealed class UNativeOwner : UActorComponent;
[UClass, RequiresOwner(typeof(ACallHost))] public sealed class UWiderPart : UNarrowPart;
[UClass] public sealed class AWrongHost : AActor
{
    [DefaultComponent] public UInheritedPart Part { get; private set; } = null!;
}
[UClass] public sealed class UCheckedCalls : UObject
{
    [UFunction(ExposeCallStatus = true)] public bool Transfer(ref int count, out float value)
    {
        value = count;
        return false;
    }
    [UFunction] public int Unchanged() => 1;
}
[UClass] public sealed class UStatusConflict : UObject
{
    [UFunction(ExposeCallStatus = true)] public int Advance() => 0;
    [UFunction] public void AdvanceWithStatus() { }
}
[UClass] public sealed class UInheritedStatusConflict : UCheckedPart
{
    [UFunction] public void AdvanceWithStatus() { }
}
[UClass] public sealed class UStatusPinConflict : UObject
{
    [UFunction(ExposeCallStatus = true)] public void Advance(int bCallSucceeded) { }
}
[UClass] public sealed class UStatusEvent : UObject
{
    [UFunction(ExposeCallStatus = true, BlueprintNativeEvent = true)] public void Advance() { }
}
#endif
