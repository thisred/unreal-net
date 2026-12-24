#if !ORBIT_STANDALONE
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyManagedComponents()
    {
        Type[] scripts = [typeof(AComponentShip), typeof(AComponentScout), typeof(UCounterBase), typeof(UCounter),
            typeof(UChargeCounter), typeof(UProbeMountBase), typeof(UProbeMount), typeof(EmptyScript)];
        var selected = Program.SelectScripts(scripts);
        string header = Program.Generate(selected, report: false);
        string legacy = Program.Generate([typeof(EmptyScript)], report: false);
        if (!selected.SequenceEqual(scripts) || header != Program.Generate(scripts.Reverse(), report: false) ||
            legacy.Contains("ORBIT_HAS_MANAGED_COMPONENTS") || legacy.Contains("OrbitFindManagedComponentClass") ||
            legacy.Contains("OrbitComponentType") || legacy.Contains("OrbitManagedComponent=") ||
            new ScriptSurface(typeof(EmptyScript)).IsComponent)
            throw new InvalidDataException("Managed components must not change legacy [OrbitScript] export.");

        var counter = new ScriptSurface(typeof(UChargeCounter));
        var mount = new ScriptSurface(typeof(UProbeMount));
        var scout = new ScriptSurface(typeof(AComponentScout));
        if (!counter.IsComponent || counter.IsObject || counter.IsActor || counter.IsSceneComponent ||
            counter.ManagedBase != typeof(UCounter) || counter.InheritedPropertyCount != 2 || counter.InheritedFunctionCount != 4 ||
            !counter.Properties.Select(p => p.Name).SequenceEqual(["Weight", "Label", "Charge"]) ||
            counter.Functions[0].DeclaringType != typeof(UCounterBase) || counter.EventSlots["NotifyDelta"] != 1 ||
            counter.LiveSlots["Label"] != 1 || counter.LiveSlots["Charge"] != 2 ||
            !mount.IsSceneComponent || mount.ManagedBase != typeof(UProbeMountBase) ||
            !mount.ObjectReferences.SetEquals([typeof(AComponentShip)]) ||
            scout.Components.Count(c => c.IsManaged) != 3 || scout.Components.Count(c => c.IsManaged && c.IsScene) != 2 ||
            scout.Components.Last().Parent != "Socket" || scout.Components.Last().Property.DeclaringType != typeof(AComponentScout))
            throw new InvalidDataException("Component inheritance lost reflected members, attachment targets or stable slots.");

        string[] expected =
        [
            "#define ORBIT_HAS_MANAGED_COMPONENTS 1",
            "UCLASS(Abstract, NotBlueprintable, BlueprintType, ClassGroup=(Orbit), meta=(OrbitManagedComponent=\"true\"))\nclass ORBITBRIDGE_API UCounterBase : public UOrbitScriptComponent",
            "UCLASS(BlueprintType, Blueprintable, ClassGroup=(Orbit), meta=(OrbitManagedComponent=\"true\", BlueprintSpawnableComponent))\nclass ORBITBRIDGE_API UCounter : public UCounterBase",
            "UChargeCounter : public UCounter", "UProbeMountBase : public UOrbitScriptSceneComponent",
            "UProbeMount : public UProbeMountBase", "ScriptType = TEXT(\"Orbit.ScriptExport.UChargeCounter\");",
            "virtual const TCHAR* OrbitComponentType() const override { return TEXT(\"Orbit.ScriptExport.UProbeMount\"); }",
            "virtual int32 Adjust_Implementation(int32 Amount)", "this->NotifyDelta.Broadcast(Argument);",
            "default: return Super::ReadScriptValue(", "TObjectPtr<AComponentShip> Pilot = nullptr;",
            "this->Counter = CreateDefaultSubobject<UChargeCounter>(TEXT(\"Counter\"));",
            "this->Socket->SetupAttachment(this->Pivot.Get());", "this->Lens->SetupAttachment(this->Socket.Get());",
            "this->Arm->SetupAttachment(this->Socket.Get());", "TObjectPtr<UProbeMount> Arm;"
        ];
        foreach (string fragment in expected)
            if (!header.Contains(fragment)) throw new InvalidDataException($"Missing managed component binding '{fragment}'.");

        int actor = header.IndexOf("class ORBITBRIDGE_API AComponentShip", StringComparison.Ordinal);
        string[] sections = header.Split(["inline UClass* OrbitFindManagedComponentClass(const FString& ManagedType)",
            "inline UClass* OrbitFindManagedReferenceClass("], StringSplitOptions.None);
        if (sections.Length != 3 || !sections[1].Contains("return UChargeCounter::StaticClass();") ||
            !sections[1].Contains("return UProbeMount::StaticClass();") || sections[1].Contains("Base::StaticClass();") ||
            !sections[2].Contains("return UCounterBase::StaticClass();") || !sections[2].Contains("return UProbeMountBase::StaticClass();") ||
            !sections[2].Contains("OrbitFindManagedComponentClass(ManagedType)") ||
            sections[1].Contains("EmptyScript") || header.Contains("#include \"\"") || header.Contains("this->Counter->SetupAttachment") ||
            header.Split("int32 Score(int32 Delta)").Length != 2 ||
            header.IndexOf("UProbeMount : public", StringComparison.Ordinal) >= actor ||
            header.IndexOf("UChargeCounter : public", StringComparison.Ordinal) >= actor)
            throw new InvalidDataException("Only concrete component classes can be created, and their native declarations must precede their owners.");

        var editor = new EditorSchema();
        Type[] mixed = [.. scripts, typeof(AEditorFields)];
        Program.Generate(mixed, editor, report: false);
        using var manifest = JsonDocument.Parse(editor.Serialize(mixed));
        VerifyDynamicReferences([.. scripts.Where(t => t != typeof(EmptyScript))]);
        if (manifest.RootElement.GetProperty("actors").GetArrayLength() != 3 ||
            manifest.RootElement.GetProperty("components").GetArrayLength() != 5 ||
            manifest.RootElement.GetProperty("staticHash").GetString() != Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(legacy))))
            throw new InvalidDataException("Only the legacy script should require native registration for this hierarchy.");

        Reject("Missing [UClass]", Program.SelectScripts([typeof(UUnmarkedComponent)]));
        Reject("Missing [UClass]", typeof(UIndirectComponent));
        Reject("U-prefixed", typeof(BadComponentName));
        Reject("Actor settings", typeof(UComponentPlayer));
        Reject("Cannot combine", typeof(UDoubleComponent));
        Reject("duplicate UE member", typeof(UReservedComponent));
        Reject("Duplicate generated UE class", typeof(UCameraCOMPONENT));
        Reject("Duplicate generated UE class", typeof(UOrbitScriptSceneComponent));
        Reject("not included in this export", typeof(UChargeCounter));
        Reject("not included in this export", typeof(AComponentShip));
        Reject("concrete component", typeof(AAbstractPart));
        Reject("Only scene components", typeof(AAttachedCounter));
        Reject("requires a [UClass] Actor", typeof(UNestedPart));
        Console.WriteLine("PASS  managed Actor and Scene components, inherited slots, concrete lookup, native defaults and editor schema.");
    }
}

[UClass] public abstract partial class UCounterBase : UActorComponent
{
    [UProperty(2)] public int Weight { get; private set; }
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)] public int Adjust(int amount) => Adjust_Implementation(amount);
    protected abstract int Adjust_Implementation(int amount);
    [GeneratedBinding, UDelegate] public void NotifyDelta(int delta) { }
    [UFunction] public abstract int Score(int delta);
}

[UClass] public partial class UCounter : UCounterBase
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public string Label { get; set; } = "";
    protected override int Adjust_Implementation(int amount) => amount * Weight;
    public override int Score(int delta) => delta + Weight;
    [UFunction] public string DescribeScore() => Label;
}

[UClass] public sealed partial class UChargeCounter : UCounter
{
    [GeneratedBinding, UProperty(3, VisibleInstanceOnly = true)] public int Charge { get; set; }
}

[UClass] public abstract partial class UProbeMountBase : USceneComponent
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public AComponentShip? Pilot { get; set; }
}
[UClass] public sealed partial class UProbeMount : UProbeMountBase { }

[UClass] public class AComponentShip : AActor
{
    [DefaultComponent] public UChargeCounter Counter { get; private set; } = null!;
    [DefaultComponent] public USceneComponent Pivot { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(Pivot))] public UProbeMount Socket { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(Socket))] public UCameraComponent Lens { get; private set; } = null!;
}
[UClass] public sealed class AComponentScout : AComponentShip
{
    [DefaultComponent(Parent = nameof(Socket))] public UProbeMount Arm { get; private set; } = null!;
}

public class UUnmarkedComponent : UActorComponent { }
[UClass] public sealed class UIndirectComponent : UUnmarkedComponent { }
[UClass] public sealed class BadComponentName : UActorComponent { }
[UClass(DefaultPawn = true)] public sealed class UComponentPlayer : UActorComponent { }
[UClass, OrbitScript] public sealed class UDoubleComponent : USceneComponent { }
[UClass] public sealed class UCameraCOMPONENT : UActorComponent { }
[UClass] public sealed class UOrbitScriptSceneComponent : USceneComponent { }
[UClass] public sealed class UReservedComponent : USceneComponent
{
    [UProperty(1)] public int OrbitComponentType { get; private set; }
}
[UClass] public sealed class AAbstractPart : AActor
{
    [DefaultComponent] public UCounterBase Counter { get; private set; } = null!;
}
[UClass] public sealed class AAttachedCounter : AActor
{
    [DefaultComponent(Parent = "Anchor")] public UChargeCounter Counter { get; private set; } = null!;
}
[UClass] public sealed class UNestedPart : UActorComponent
{
    [DefaultComponent] public USceneComponent Pivot { get; private set; } = null!;
}
#endif
