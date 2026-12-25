#if !ORBIT_STANDALONE
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyActorInheritance()
    {
        Type[] damage = [typeof(AAttacker), typeof(AUnit), typeof(AZUnitBase), typeof(AViewBase), typeof(AViewLeaf)];
        Type[] family = [.. damage, typeof(AInputBase), typeof(AInputLeaf), typeof(ARunnerBase), typeof(APlayerRunner),
            typeof(ASimpleParent), typeof(ASimpleChild), typeof(ASoloAbstract)];
        var editor = new EditorSchema();
        string header = Program.Generate(family, editor, report: false);
        using var manifest = JsonDocument.Parse(editor.Serialize(family));
        var layouts = manifest.RootElement.GetProperty("actors").EnumerateArray()
            .ToDictionary(item => item.GetProperty("nativeName").GetString()!);
        if (header != Program.Generate(family.Reverse(), report: false) ||
            !layouts.Keys.SequenceEqual(family.Select(t => t.Name).Order(StringComparer.Ordinal)) ||
            family.Any(t => layouts[t.Name].TryGetProperty("managedDamage", out var flag) !=
                (damage.Contains(t) && t != typeof(AViewBase)) || flag.ValueKind is not (JsonValueKind.Undefined or JsonValueKind.True)) ||
            layouts[nameof(APlayerRunner)].GetProperty("characterDefaults").GetRawText() !=
                """{"capsuleHalfHeight":95,"capsuleRadius":32}""" ||
            manifest.RootElement.GetProperty("staticHash").GetString() != Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(Program.Generate([], report: false)))))
            throw new InvalidDataException("Damage overrides must follow inherited dispatch without changing the editor's native hash.");

        var child = new ScriptSurface(typeof(AAttacker));
        if (child.ActorBase != ScriptActorBase.Actor || child.ManagedBase != typeof(AUnit) ||
            child.InheritedPropertyCount != 1 || child.InheritedFunctionCount != 1 ||
            !child.Properties.Select(p => p.Name).SequenceEqual(["Strength", "Alert", "Ammo"]) ||
            !child.Components.Select(c => c.Name).SequenceEqual(["Pivot", "Barrel"]) ||
            child.Components[0].Property.DeclaringType != typeof(AZUnitBase) ||
            child.ActorClasses.Single().Property.DeclaringType != typeof(AZUnitBase) ||
            child.Functions[0].DeclaringType != typeof(AZUnitBase))
            throw new InvalidDataException("Inherited Actor members lost their declaring types or order.");

        int root = header.IndexOf("UCLASS(Abstract, NotBlueprintable, BlueprintType)\nclass ORBITBRIDGE_API AZUnitBase : public AOrbitManagedActor", StringComparison.Ordinal);
        int middle = header.IndexOf("AUnit : public AZUnitBase", StringComparison.Ordinal);
        int leaf = header.IndexOf("AAttacker : public AUnit", StringComparison.Ordinal);
        if (root < 0 || middle <= root || leaf <= middle ||
            !header.Contains("return AZUnitBase::StaticClass();") ||
            header.Split("this->Pivot = CreateDefaultSubobject").Length != 2 ||
            header.Split("TSubclassOf<AActor> UnitType;").Length != 2 ||
            header.Split("int32 Power(int32 Bonus)").Length != 2 ||
            header.Split("return DispatchManagedDamage(").Length != 3 ||
            !header.Contains("return DispatchManagedDamage(InAmount, Event, InstigatorController, Causer);") ||
            !header[leaf..].Contains("this->Barrel->SetupAttachment(this->Pivot.Get());") ||
            !header[leaf..].Contains("case 1: return -2;") ||
            !header[leaf..].Contains("case 3: return this->ReadDefaultComponent(this->Pivot.Get(),") ||
            !header[leaf..].Contains("case 4: return this->ReadDefaultComponent(this->Barrel.Get(),") ||
            !header[leaf..].Contains("default: return Super::ReadScriptValue("))
            throw new InvalidDataException("Actor constructors must reuse inherited subobjects and bind them after all properties.");

        if (!header.Contains("AViewLeaf : public AViewBase") || !header.Contains("AViewBase : public AOrbitManagedPawn") ||
            !header.Contains("APlayerRunner : public ARunnerBase") || !header.Contains("DefaultPawnClass = APlayerRunner::StaticClass();") ||
            !header.Contains("AInputLeaf : public AInputBase") || !header.Contains("PlayerControllerClass = AInputLeaf::StaticClass();") ||
            !header.Contains("InitCapsuleSize(this->GetCapsuleComponent()->GetUnscaledCapsuleRadius(), 95.0f)") ||
            !header.Contains("BuildScenePreview(this, TEXT(\"UnitPreview\"), this->Brightness)"))
            throw new InvalidDataException("Missing inherited player configuration, preview or native game mode.");

        Reject("not included in this export", typeof(AUnit));
        Reject("concrete", typeof(AInvalidAbstractPlayer));
        Reject("RootName on the first", typeof(AZUnitBase), typeof(ARenamedUnit));
        Reject("inherited RootName", typeof(AZUnitBase), typeof(AClashingUnit));
        Reject("CapsuleHalfHeight", typeof(ARunnerBase), typeof(ASmallRunner));
        Reject("Only one editor preview", typeof(AViewBase), typeof(AViewLeaf), typeof(ADuplicateView));
        Console.WriteLine("PASS  native Actor hierarchies, inherited components, player defaults, static editor layout and validation.");
    }
}

[UClass, ActorDefaults(RootName = "UnitRoot")]
public abstract class AZUnitBase : AActor<int>
{
    [UProperty(2)] public int Strength { get; private set; }
    [DefaultComponent] public USceneComponent Pivot { get; private set; } = null!;
    [ActorClassProperty(typeof(AZUnitBase))] public ActorClass? UnitType { get; private set; }
    [UFunction] public abstract int Power(int bonus);
    public override float TakeDamage(float damage) => base.TakeDamage(damage);
}

[UClass] public class AUnit : AZUnitBase
{
    public override int Power(int bonus) => Strength + bonus;
}

[UClass] public sealed class AAttacker : AUnit
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public string Alert { get; set; } = "";
    [UProperty(3)] public int Ammo { get; private set; }
    [DefaultComponent(Parent = nameof(Pivot))] public USceneComponent Barrel { get; private set; } = null!;
    public override int Power(int bonus) => base.Power(bonus) + Ammo;
    public override float TakeDamage(float damage) => base.TakeDamage(damage * 0.5f);
}

[UClass] public class ASimpleParent : AActor { }
[UClass] public sealed class ASimpleChild : ASimpleParent { }
[UClass] public abstract class ASoloAbstract : AActor { }
[UClass] public abstract class AInputBase : APlayerController { }
[UClass(DefaultPlayerController = true)] public sealed class AInputLeaf : AInputBase { }
[UClass, CharacterDefaults(CapsuleRadius = 32)] public abstract class ARunnerBase : ACharacter { }
[UClass(DefaultPawn = true), CharacterDefaults(CapsuleHalfHeight = 95)] public sealed class APlayerRunner : ARunnerBase { }
[UClass] public abstract class AViewBase : APawn
{
    [UProperty(5)] public int Amount { get; private set; }
    [UProperty(1.0f)] public float Brightness { get; private set; }
}
[UClass] public class AViewLeaf : AViewBase
{
    public override float TakeDamage(float damage) => base.TakeDamage(damage + Amount);
    [EditorPreview("UnitPreview", LightScaleProperty = nameof(Brightness))] public static ScenePreview View() => new();
}

[UClass(DefaultPawn = true)] public abstract class AInvalidAbstractPlayer : APawn { }
[UClass, ActorDefaults(RootName = "NewRoot")] public abstract class ARenamedUnit : AZUnitBase { }
[UClass] public abstract class AClashingUnit : AZUnitBase
{
    [DefaultComponent] public USceneComponent UnitRoot { get; private set; } = null!;
}
[UClass, CharacterDefaults(CapsuleHalfHeight = 24)] public sealed class ASmallRunner : ARunnerBase { }
[UClass] public sealed class ADuplicateView : AViewLeaf
{
    [EditorPreview("SecondPreview")] public static ScenePreview Another() => new();
}
#endif
