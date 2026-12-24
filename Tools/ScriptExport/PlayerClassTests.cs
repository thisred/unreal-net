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
        Reject("derived directly", typeof(AIndirectPawn));
        Reject("Duplicate generated UE class", typeof(AOrbitManagedPawn));
        Reject("Duplicate generated UE class", typeof(AOrbitManagedOwner));
        Reject("duplicate UE member", typeof(APawnFieldCollision));
        Reject("duplicate UE member", typeof(ACharacterFieldCollision));
        Reject("duplicate UE member", typeof(AControllerFieldCollision));
        Reject("duplicate UE member", typeof(ABridgeCollision));
        VerifyPlayerGameMode();
        Console.WriteLine("PASS  native player bases, schema compatibility, static editor classes and inherited names.");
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
            header.Contains("return AOrbitPlayerGameMode::StaticClass();"))
        {
            throw new InvalidDataException("Expected the optional native game mode after the selected player classes.");
        }
        string normal = Program.Generate([typeof(AScoutCharacter), typeof(AScoutController)], report: false);
        string pawnOnly = Program.Generate([typeof(ADefaultDrone)], report: false);
        string controllerOnly = Program.Generate([typeof(ADefaultCommander)], report: false);
        if (normal.Contains("GameModeBase.h") || normal.Contains("AOrbitPlayerGameMode") ||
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
        Console.WriteLine("PASS  optional player game mode, independent defaults, editor hash and invalid selections.");
    }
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
