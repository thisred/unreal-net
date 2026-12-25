#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyPlayerClasses()
    {
        Type[] players = [typeof(AScoutPawn), typeof(AScoutCharacter), typeof(AScoutController), typeof(APlayerWithCamera)];
        Type[] all = [.. players, typeof(AStatefulProbe), typeof(AEditorFields)];
        var editor = new EditorSchema();
        string header = Program.Generate(all, editor, report: false);
        if (header != Program.Generate(all.Reverse(), report: false) ||
            !header.Contains("AScoutPawn : public AOrbitManagedPawn") ||
            !header.Contains("AScoutCharacter : public AOrbitManagedCharacter") ||
            !header.Contains("AScoutController : public AOrbitManagedPlayerController") ||
            !header.Contains("AStatefulProbe : public AOrbitManagedActor") ||
            !header.Contains("return AScoutController::StaticClass();") ||
            !header.Contains("this->View->SetupAttachment(GetRootComponent());") ||
            !header.Contains("return DispatchManagedDamage(") || !header.Contains("int32 Boost(int32 Amount)"))
        {
            throw new InvalidDataException("Unexpected player class inheritance, components or dispatch.");
        }
        foreach (var type in players.Take(3).Append(typeof(AStatefulProbe)))
        {
            string parent = type == typeof(AStatefulProbe) ? "" : "|base:" + type.BaseType!.Name;
            byte[] shape = Encoding.UTF8.GetBytes("orbit-actor-v2/" + type.FullName + parent);
            if (new ScriptSurface(type).Schema != BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(shape)))
            {
                throw new InvalidDataException($"Unexpected native parent in schema for {type.Name}.");
            }
        }
        using var manifest = JsonDocument.Parse(editor.Serialize(all));
        var layouts = manifest.RootElement.GetProperty("actors").EnumerateArray()
            .ToDictionary(a => a.GetProperty("nativeName").GetString()!);
        string native = Program.Generate([], report: false);
        if (layouts.Count != 6 || !layouts[nameof(APlayerWithCamera)].GetProperty("managedDamage").GetBoolean() ||
            layouts[nameof(AEditorFields)].TryGetProperty("actorBase", out _) ||
            layouts[nameof(AStatefulProbe)].TryGetProperty("actorBase", out _) ||
            layouts[nameof(AScoutPawn)].GetProperty("actorBase").GetString() != "Pawn" ||
            layouts[nameof(AScoutCharacter)].GetProperty("actorBase").GetString() != "Character" ||
            layouts[nameof(AScoutController)].GetProperty("actorBase").GetString() != "PlayerController" ||
            layouts.Values.Any(c => c.TryGetProperty("defaultPlayer", out _)) ||
            manifest.RootElement.GetProperty("staticHash").GetString() != Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(native))))
        {
            throw new InvalidDataException("Player roots must be dynamic unless they need native behavior such as a damage override.");
        }
        Reject("Missing [UClass]", typeof(AUserPawnBase));
        Reject("Missing [UClass]", typeof(AIndirectPawn));
        Reject("Duplicate generated UE class", typeof(AOrbitManagedPawn));
        Reject("Duplicate generated UE class", typeof(AOrbitManagedOwner));
        Reject("Duplicate generated UE class", typeof(AOrbitBlueprintPawn));
        Reject("Duplicate generated UE class", typeof(AOrbitBlueprintCharacter));
        Reject("Duplicate generated UE class", typeof(AOrbitBlueprintPlayerController));
        Reject("Duplicate generated UE class", typeof(AOrbitBlueprintPlayerLayout));
        Reject("duplicate UE member", typeof(APawnFieldCollision));
        Reject("duplicate UE member", typeof(ACharacterFieldCollision));
        Reject("duplicate UE member", typeof(AControllerFieldCollision));
        Reject("duplicate UE member", typeof(ABridgeCollision));
        VerifyPlayerGameMode();
        VerifyEditorPlayers();
        VerifyActorInheritance();
        VerifyCharacterDefaults();
        VerifyHudCommands();
        Console.WriteLine("PASS  dynamic player bases, schema compatibility, native fallbacks and inherited names.");
    }

    private static void VerifyEditorPlayers()
    {
        Type[] players = [typeof(AEditorHeroBase), typeof(AEditorHero), typeof(AInputBase), typeof(AInputLeaf),
            typeof(AViewBase), typeof(AEditorDrone)];
        VerifyDynamicReferences(players);
        using var document = JsonDocument.Parse(Manifest(players));
        var actors = document.RootElement.GetProperty("actors").EnumerateArray()
            .ToDictionary(a => a.GetProperty("managedName").GetString()!);
        foreach (var type in players)
        {
            var layout = actors[type.FullName!];
            var expected = new ScriptSurface(type);
            if (layout.GetProperty("actorBase").GetString() != expected.ActorBase.ToString() ||
                layout.GetProperty("schema").GetString() != expected.Schema.ToString("X16") ||
                layout.TryGetProperty("parent", out var parent) != (expected.ManagedBase != null) ||
                expected.ManagedBase != null && parent.GetString() != expected.ManagedBase.FullName ||
                layout.TryGetProperty("defaultPlayer", out var selected) != (type == typeof(AEditorHero) || type == typeof(AInputLeaf)) ||
                selected.ValueKind is not (JsonValueKind.Undefined or JsonValueKind.True))
                throw new InvalidDataException($"Unexpected inherited player base, parent, schema or selection for {type}.");
        }
        var hero = actors[typeof(AEditorHero).FullName!];
        if (hero.GetProperty("references")[0].GetString() != typeof(AInputBase).FullName ||
            hero.GetProperty("defaultComponents")[1].GetProperty("parent").GetString() != "Pivot" ||
            actors[typeof(AEditorDrone).FullName!].GetProperty("fields").GetArrayLength() != 2)
            throw new InvalidDataException("Dynamic players lost typed controller references, attached cameras or inherited slots.");
        using var drone = JsonDocument.Parse(Manifest(typeof(ADefaultDrone)));
        var pawn = drone.RootElement.GetProperty("actors")[0];
        if (pawn.GetProperty("actorBase").GetString() != "Pawn" || !pawn.GetProperty("defaultPlayer").GetBoolean())
            throw new InvalidDataException("Pawn selection was not included in the editor manifest.");
        VerifyNativeReferences([typeof(APlayerLayoutConflict)],
            [typeof(AEditorHeroBase), typeof(AEditorHero), typeof(AInputBase), typeof(AInputLeaf), typeof(ANativeHero)]);
        Console.WriteLine("PASS  dynamic player inheritance, typed player dependencies, cameras and default selections.");
    }

    private static void VerifyCharacterDefaults()
    {
        Type[] family = [typeof(AConfiguredRunner), typeof(ALateRunner), typeof(AInheritedRunner), typeof(AEmptyRunner)];
        VerifyDynamicReferences(family);
        using var manifest = JsonDocument.Parse(Manifest(family));
        var actors = manifest.RootElement.GetProperty("actors").EnumerateArray()
            .ToDictionary(a => a.GetProperty("nativeName").GetString()!);
        var runner = actors[nameof(AConfiguredRunner)];
        var child = actors[nameof(ALateRunner)];
        var leaf = actors[nameof(AInheritedRunner)];
        var empty = actors[nameof(AEmptyRunner)];
        var parts = child.GetProperty("defaultComponents");
        if (runner.GetProperty("characterDefaults").GetRawText() !=
                """{"canJump":false,"capsuleHalfHeight":88,"capsuleRadius":36,"maxWalkSpeed":510}""" ||
            child.GetProperty("characterDefaults").GetRawText() !=
                """{"baseEyeHeight":62.5,"brakingDecelerationWalking":10,"canCrouch":true,"canJump":false,"capsuleHalfHeight":88,"capsuleRadius":36,"maxAcceleration":1200,"maxStepHeight":0,"maxWalkSpeed":0,"orientRotationToMovement":true,"useControllerRotationPitch":false,"useControllerRotationRoll":false,"useControllerRotationYaw":true}""" ||
            child.GetProperty("actorDefaults").GetProperty("tags")[0].GetString() != "Runner" ||
            parts[0].GetRawText() != runner.GetProperty("defaultComponents")[0].GetRawText() ||
            parts[0].GetProperty("cameraDefaults").GetRawText() != """{"motionBlurAmount":0,"z":64}""" ||
            parts[1].GetProperty("parent").GetString() != "View" ||
            parts[1].GetProperty("cameraDefaults").GetRawText() !=
                """{"applyPhysicalCameraExposure":false,"bloomIntensity":0,"exposureBias":-1.25,"fieldOfView":360,"manualExposure":true,"usePawnControlRotation":false,"x":-2,"y":3}""" ||
            leaf.GetProperty("defaultComponents").GetRawText() != parts.GetRawText() ||
            leaf.GetProperty("characterDefaults").GetRawText() != child.GetProperty("characterDefaults").GetRawText() ||
            empty.TryGetProperty("characterDefaults", out _) ||
            empty.GetProperty("defaultComponents")[0].TryGetProperty("cameraDefaults", out _))
            throw new InvalidDataException("Character and camera defaults must preserve explicit zero/false, inherited settings and omitted axes.");

        const string shape = "orbit-actor-v2/Orbit.ScriptExport.AConfiguredRunner|base:ACharacter" +
            "|character-defaults:CanJump=false:CapsuleHalfHeight=88:CapsuleRadius=36:MaxWalkSpeed=510" +
            "|component:UCameraComponent:View:|camera-defaults:MotionBlurAmount=0:Z=64";
        if (new ScriptSurface(typeof(AConfiguredRunner)).Schema !=
            BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape))))
            throw new InvalidDataException("Explicit camera and character settings must be part of the layout schema.");

        var inherited = Program.Generate(family, report: false);
        if (inherited.Split("this->View->SetRelativeLocation(").Length != 2 ||
            inherited.Split("InitCapsuleSize(").Length != 2 ||
            !inherited.Contains("this->GetCharacterMovement()->MaxWalkSpeed = 0.0f;") ||
            !inherited.Contains("this->Rear->SetRelativeLocation(FVector(-2.0f, 3.0f, 0.0f));") ||
            !inherited.Contains("this->Rear->PostProcessSettings.AutoExposureMethod = AEM_Manual;") ||
            !inherited.Contains("this->Rear->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;"))
            throw new InvalidDataException("Native constructors must apply explicit overrides on each declaring class only.");
        var header = Program.Generate([typeof(AConfiguredRunner)], report: false);
        if (!header.Contains("InitCapsuleSize(36.0f, 88.0f)") ||
            !header.Contains("MaxWalkSpeed = 510.0f;") ||
            !header.Contains("GetNavAgentPropertiesRef().bCanJump = false;") ||
            !header.Contains("this->View->SetRelativeLocation(FVector(0.0f, 0.0f, 64.0f))") ||
            !header.Contains("this->View->PostProcessSettings.bOverride_MotionBlurAmount = true;") ||
            !header.Contains("this->View->PostProcessSettings.MotionBlurAmount = 0.0f;") ||
            header.Contains("bOverride_BloomIntensity") || header.Contains("MaxAcceleration =") ||
            header.IndexOf("this->View = CreateDefaultSubobject", StringComparison.Ordinal) >
                header.IndexOf("this->View->SetRelativeLocation", StringComparison.Ordinal))
            throw new InvalidDataException("Character and camera defaults were not correctly applied.");
        Reject("[CharacterDefaults] requires", typeof(AWrongCharacterDefaults));
        Reject("[CameraDefaults] requires", typeof(AWrongCameraDefaults));
        Reject("CapsuleHalfHeight", typeof(AInvalidCapsule));
        Reject("FieldOfView", typeof(AInvalidCamera));
        Reject("MaxWalkSpeed", typeof(ANegativeWalkSpeed));
        Reject("BaseEyeHeight", typeof(ANonFiniteHeight));
        Reject("BloomIntensity", typeof(ANegativeBloom));
        Reject("[CameraDefaults] requires", typeof(AMissingCamera));
        Console.WriteLine("PASS  inherited dynamic character and camera defaults, native constructors, schema, omitted fields and invalid values.");
    }

    private static void VerifyHudCommands()
    {
        static void Expect<T>(Action draw) where T : Exception
        {
            try { draw(); }
            catch (T) { return; }
            throw new InvalidDataException($"Expected {typeof(T).Name} for invalid HUD input.");
        }

        var hud = new HudCanvas();
        var color = new FLinearColor(1, 1, 1);
        Expect<ArgumentOutOfRangeException>(() => hud.DrawRect(float.NaN, 0, 1, 1, color));
        Expect<ArgumentOutOfRangeException>(() => hud.DrawText("A", 0, 0, 0, color));
        Expect<ArgumentException>(() => hud.DrawText("a\0b", 0, 0, 16, color));
        hud.DrawText(new string('a', 65536), 0, 0, 16, color);
        Expect<ArgumentException>(() => hud.DrawText("b", 0, 0, 16, color));
        hud.Clear();
        for (int i = 0; i < 2048; i++) hud.DrawRect(i, 0, 1, 1, color);
        Expect<InvalidOperationException>(() => hud.DrawRect(0, 0, 1, 1, color));
        hud.Clear();
        hud.DrawText("HUD", 0, 0, 16, color, centerX: true, bold: true);
        Console.WriteLine("PASS  HUD command and UTF-16 limits, invalid inputs and buffer reuse.");
    }

    private static void VerifyPlayerGameMode()
    {
        Type[] all = [typeof(ADefaultHero), typeof(ADefaultCommander), typeof(AEditorFields)];
        var editor = new EditorSchema();
        string header = Program.Generate(all, editor, report: false);
        int include = header.IndexOf("#include \"GameFramework/GameModeBase.h\"", StringComparison.Ordinal);
        int mode = header.IndexOf("class ORBITBRIDGE_API AOrbitPlayerGameMode : public AGameModeBase", StringComparison.Ordinal);
        if (header != Program.Generate(all.Reverse(), report: false) ||
            include < 0 || include >= header.IndexOf("#include \"OrbitScriptTypes.generated.h\"", StringComparison.Ordinal) ||
            mode <= header.IndexOf("ADefaultHero : public AOrbitManagedCharacter", StringComparison.Ordinal) ||
            mode <= header.IndexOf("ADefaultCommander : public AOrbitManagedPlayerController", StringComparison.Ordinal) ||
            !header.Contains("DefaultPawnClass = ADefaultHero::StaticClass();") ||
            !header.Contains("PlayerControllerClass = ADefaultCommander::StaticClass();") ||
            !header.Contains("#include \"OrbitHUD.h\"") || !header.Contains("HUDClass = AOrbitHUD::StaticClass();") ||
            !header.Contains("virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override") ||
            !header.Contains("""OrbitNative::ConfigurePlayerDefaults(*this, TEXT("Orbit.ScriptExport.ADefaultHero"), TEXT("Orbit.ScriptExport.ADefaultCommander"), ErrorMessage);""" +
                "\n        Super::InitGame(MapName, Options, ErrorMessage);") ||
            header.Contains("return AOrbitPlayerGameMode::StaticClass();"))
        {
            throw new InvalidDataException("Expected the optional native game mode after the selected player classes.");
        }
        string normal = Program.Generate([typeof(AScoutCharacter), typeof(AScoutController)], report: false);
        string pawnOnly = Program.Generate([typeof(ADefaultDrone)], report: false);
        string controllerOnly = Program.Generate([typeof(ADefaultCommander)], report: false);
        if (!normal.Contains("AOrbitPlayerGameMode") || !normal.Contains("HUDClass = AOrbitHUD::StaticClass();") ||
            !normal.Contains("""OrbitNative::ConfigurePlayerDefaults(*this, TEXT(""), TEXT(""), ErrorMessage);""") ||
            normal.Contains("DefaultPawnClass =") || normal.Contains("PlayerControllerClass =") ||
            !pawnOnly.Contains("""OrbitNative::ConfigurePlayerDefaults(*this, TEXT("Orbit.ScriptExport.ADefaultDrone"), TEXT(""), ErrorMessage);""") ||
            !controllerOnly.Contains("""OrbitNative::ConfigurePlayerDefaults(*this, TEXT(""), TEXT("Orbit.ScriptExport.ADefaultCommander"), ErrorMessage);""") ||
            !pawnOnly.Contains("DefaultPawnClass = ADefaultDrone::StaticClass();") || pawnOnly.Contains("PlayerControllerClass =") ||
            !controllerOnly.Contains("PlayerControllerClass = ADefaultCommander::StaticClass();") || controllerOnly.Contains("DefaultPawnClass ="))
        {
            throw new InvalidDataException("Unspecified player defaults must remain inherited.");
        }
        using var manifest = JsonDocument.Parse(editor.Serialize(all));
        string staticHeader = Program.Generate([], report: false);
        if (manifest.RootElement.GetProperty("staticHash").GetString() != Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(staticHeader))) ||
            manifest.RootElement.GetProperty("actors").GetArrayLength() != 3)
        {
            throw new InvalidDataException("Selecting dynamic player classes must leave the native editor layout unchanged.");
        }
        Reject("DefaultPawn requires", typeof(AInvalidDefaultPawn));
        Reject("DefaultPlayerController requires", typeof(AInvalidDefaultController));
        Reject("Cannot select both", typeof(ADoubleSelection));
        Reject("Duplicate DefaultPawn", typeof(ADefaultDrone), typeof(ADefaultHero));
        Reject("Duplicate DefaultPlayerController", typeof(ADefaultCommander), typeof(ASecondCommander));
        Reject("Duplicate generated UE class", typeof(AOrbitPlayerGameMode));
        Reject("Duplicate generated UE class", typeof(AOrbitHUD));
        Console.WriteLine("PASS  optional player game mode, independent defaults, editor hash and invalid selections.");
    }
}

[UClass, CharacterDefaults(CapsuleRadius = 36, CapsuleHalfHeight = 88, MaxWalkSpeed = 510, CanJump = false)]
public class AConfiguredRunner : ACharacter
{
    [DefaultComponent, CameraDefaults(Z = 64, MotionBlurAmount = 0)]
    public UCameraComponent View { get; private set; } = null!;
}

[UClass, ActorDefaults(Tags = new[] { "Runner" }),
 CharacterDefaults(MaxWalkSpeed = 0, MaxAcceleration = 1200, BrakingDecelerationWalking = 10, MaxStepHeight = 0,
    CanCrouch = true, OrientRotationToMovement = true, UseControllerRotationYaw = true,
    UseControllerRotationPitch = false, UseControllerRotationRoll = false, BaseEyeHeight = 62.5f)]
public class ALateRunner : AConfiguredRunner
{
    [DefaultComponent(Parent = nameof(View)), CameraDefaults(X = -2, Y = 3, FieldOfView = 360,
        UsePawnControlRotation = false, ManualExposure = true, ApplyPhysicalCameraExposure = false,
        ExposureBias = -1.25f, BloomIntensity = 0)]
    public UCameraComponent Rear { get; private set; } = null!;
}
[UClass] public sealed class AInheritedRunner : ALateRunner { }
[UClass, CharacterDefaults] public sealed class AEmptyRunner : ACharacter
{
    [DefaultComponent, CameraDefaults] public UCameraComponent View { get; private set; } = null!;
}
[UClass, CharacterDefaults(MaxWalkSpeed = -1)] public sealed class ANegativeWalkSpeed : ACharacter { }
[UClass, CharacterDefaults(BaseEyeHeight = float.PositiveInfinity)] public sealed class ANonFiniteHeight : ACharacter { }
[UClass] public sealed class ANegativeBloom : AActor
{
    [DefaultComponent, CameraDefaults(BloomIntensity = -1)] public UCameraComponent View { get; private set; } = null!;
}
[UClass] public sealed class AMissingCamera : AActor
{
    [CameraDefaults] public UCameraComponent View { get; private set; } = null!;
}

[UClass, CharacterDefaults(MaxWalkSpeed = 123)] public sealed class AWrongCharacterDefaults : APawn { }
[UClass, CharacterDefaults(CapsuleRadius = 62, CapsuleHalfHeight = 12)] public sealed class AInvalidCapsule : ACharacter { }
[UClass]
public sealed class AWrongCameraDefaults : AActor
{
    [DefaultComponent, CameraDefaults(Z = 70)]
    public USceneComponent View { get; private set; } = null!;
}
[UClass]
public sealed class AInvalidCamera : AActor
{
    [DefaultComponent, CameraDefaults(FieldOfView = float.NaN)]
    public UCameraComponent View { get; private set; } = null!;
}

[UClass] public sealed class AScoutPawn : APawn { }
[UClass] public sealed class AScoutCharacter : ACharacter { }
[UClass] public sealed class AScoutController : APlayerController { }
[UClass] public sealed class AStatefulProbe : AActor<int> { }
[UClass(DefaultPawn = true)] public sealed class ADefaultDrone : APawn { }
[UClass(DefaultPawn = true)] public sealed class ADefaultHero : ACharacter { }
[UClass(DefaultPlayerController = true)] public sealed class ADefaultCommander : APlayerController { }
[UClass(DefaultPlayerController = true)] public sealed class ASecondCommander : APlayerController { }
[UClass(DefaultPawn = true)] public sealed class AInvalidDefaultPawn : AActor { }
[UClass(DefaultPlayerController = true)] public sealed class AInvalidDefaultController : APawn { }
[UClass(DefaultPawn = true, DefaultPlayerController = true)] public sealed class ADoubleSelection : APawn { }
[UClass] public sealed class AOrbitPlayerGameMode : AActor { }
[UClass] public sealed class AOrbitHUD : AActor { }

[UClass]
public sealed class APlayerWithCamera : ACharacter
{
    [DefaultComponent] public UCameraComponent View { get; private set; } = null!;
    [UProperty(3)] public int Bonus { get; private set; }
    [UFunction] public int Boost(int amount) => amount + Bonus;
    public override float TakeDamage(float amount) => base.TakeDamage(amount);
}

public class AUserPawnBase : APawn { }
[UClass] public sealed class AIndirectPawn : AUserPawnBase { }
[UClass] public sealed class AOrbitManagedPawn : AActor { }
[UClass] public sealed class AOrbitManagedOwner : AActor { }
[UClass] public sealed class AOrbitBlueprintPawn : APawn { }
[UClass] public sealed class AOrbitBlueprintCharacter : ACharacter { }
[UClass] public sealed class AOrbitBlueprintPlayerController : APlayerController { }
[UClass] public sealed class AOrbitBlueprintPlayerLayout : AActor { }
[UClass] public sealed class APlayerLayoutConflict : ACharacter
{
    [UProperty(0)] public int ManagedPlayerLayout { get; private set; }
}
[UClass] public sealed class AEditorDrone : AViewBase { }
[UClass] public abstract class AEditorHeroBase : ACharacter
{
    [DefaultComponent] public USceneComponent Pivot { get; private set; } = null!;
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public AInputBase? Driver { get; set; }
}
[UClass(DefaultPawn = true)] public sealed class AEditorHero : AEditorHeroBase
{
    [DefaultComponent(Parent = nameof(Pivot))] public UCameraComponent Camera { get; private set; } = null!;
}
[UClass, CharacterDefaults(MaxWalkSpeed = 400)] public sealed class ANativeHero : AEditorHeroBase
{
    [UProperty(0)] public int ManagedPlayerLayout { get; private set; }
    public override float TakeDamage(float amount) => base.TakeDamage(amount);
}

[UClass]
public sealed class APawnFieldCollision : APawn
{
    [UProperty(1)] public int AutoPossessPlayer { get; private set; }
}

[UClass]
public sealed class ACharacterFieldCollision : ACharacter
{
    [DefaultComponent] public UStaticMeshComponent CharacterMesh0 { get; private set; } = null!;
}

[UClass]
public sealed class AControllerFieldCollision : APlayerController
{
    [DefaultComponent] public USceneComponent TransformComponent0 { get; private set; } = null!;
}

[UClass]
public sealed class ABridgeCollision : AActor
{
    [UFunction] public int GetOrbitScriptBridge() => 0;
}
#endif
