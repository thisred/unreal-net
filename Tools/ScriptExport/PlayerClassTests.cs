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
        var layouts = manifest.RootElement.GetProperty("actors").EnumerateArray().Select(a => a.GetProperty("nativeName").GetString());
        string native = Program.Generate(players, report: false);
        if (!layouts.SequenceEqual([nameof(AEditorFields), nameof(AStatefulProbe)]) ||
            manifest.RootElement.GetProperty("staticHash").GetString() != Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(native))))
        {
            throw new InvalidDataException("Player classes must stay in the static editor schema.");
        }
        Reject("Missing [UClass]", typeof(AUserPawnBase));
        Reject("Missing [UClass]", typeof(AIndirectPawn));
        Reject("Duplicate generated UE class", typeof(AOrbitManagedPawn));
        Reject("Duplicate generated UE class", typeof(AOrbitManagedOwner));
        Reject("duplicate UE member", typeof(APawnFieldCollision));
        Reject("duplicate UE member", typeof(ACharacterFieldCollision));
        Reject("duplicate UE member", typeof(AControllerFieldCollision));
        Reject("duplicate UE member", typeof(ABridgeCollision));
        VerifyPlayerGameMode();
        VerifyActorInheritance();
        VerifyCharacterDefaults();
        VerifyHudCommands();
        Console.WriteLine("PASS  native player bases, schema compatibility, static editor classes and inherited names.");
    }

    private static void VerifyCharacterDefaults()
    {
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
        Console.WriteLine("PASS  generated character and camera defaults, omitted fields and invalid values.");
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
        Type[] native = [typeof(ADefaultHero), typeof(ADefaultCommander)];
        Type[] all = [.. native, typeof(AEditorFields)];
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
            header.Contains("return AOrbitPlayerGameMode::StaticClass();"))
        {
            throw new InvalidDataException("Expected the optional native game mode after the selected player classes.");
        }
        string normal = Program.Generate([typeof(AScoutCharacter), typeof(AScoutController)], report: false);
        string pawnOnly = Program.Generate([typeof(ADefaultDrone)], report: false);
        string controllerOnly = Program.Generate([typeof(ADefaultCommander)], report: false);
        if (normal.Contains("GameModeBase.h") || normal.Contains("AOrbitPlayerGameMode") || normal.Contains("OrbitHUD.h") ||
            !pawnOnly.Contains("DefaultPawnClass = ADefaultDrone::StaticClass();") || pawnOnly.Contains("PlayerControllerClass =") ||
            !controllerOnly.Contains("PlayerControllerClass = ADefaultCommander::StaticClass();") || controllerOnly.Contains("DefaultPawnClass ="))
        {
            throw new InvalidDataException("Unspecified player defaults must remain inherited.");
        }
        using var manifest = JsonDocument.Parse(editor.Serialize(all));
        string staticHeader = Program.Generate(native, report: false);
        if (manifest.RootElement.GetProperty("staticHash").GetString() != Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(staticHeader))) ||
            manifest.RootElement.GetProperty("actors").GetArrayLength() != 1)
        {
            throw new InvalidDataException("Player defaults must be part of the native editor layout.");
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
public sealed class AConfiguredRunner : ACharacter
{
    [DefaultComponent, CameraDefaults(Z = 64, MotionBlurAmount = 0)]
    public UCameraComponent View { get; private set; } = null!;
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
