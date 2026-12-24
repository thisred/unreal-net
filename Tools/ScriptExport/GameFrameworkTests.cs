#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyGameFramework()
    {
        Type[] native = [typeof(ASessionRules), typeof(ASessionChild), typeof(ASessionState),
            typeof(ASessionPlayer), typeof(ASessionSecondPlayer), typeof(AMatchRules), typeof(AMatchBoard),
            typeof(USessionInstance)];
        Type[] all = [.. native, typeof(ASessionPawn), typeof(ASessionController)];
        VerifyReferenceGroups(all, native);
        var mode = new ScriptSurface(typeof(ASessionRules));
        const string shape = "orbit-actor-v2/Orbit.ScriptExport.ASessionRules|native-actor:Orbit.Bindings.AGameModeBase" +
            "|game-state:Orbit.ScriptExport.ASessionState|player-state:Orbit.ScriptExport.ASessionPlayer";
        if (!mode.IsGameMode || !mode.ObjectReferences.SetEquals([typeof(ASessionState), typeof(ASessionPlayer)]) ||
            mode.Schema != BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape))))
            throw new InvalidDataException("The chosen gameplay classes must participate in the native schema.");

        string header = Program.Generate(all, report: false);
        string[] expected =
        [
            "#include \"Engine/GameInstance.h\"", "#include \"GameFramework/GameMode.h\"",
            "#include \"GameFramework/GameState.h\"", "#include \"GameFramework/GameStateBase.h\"",
            "#include \"GameFramework/PlayerState.h\"", "USessionInstance : public UGameInstance, public IOrbitObjectBinding",
            "AMatchRules : public AGameMode, public IOrbitManagedOwner", "GameStateClass = AMatchBoard::StaticClass();",
            "ASessionRules : public AGameModeBase, public IOrbitManagedOwner", "GameStateClass = ASessionState::StaticClass();",
            "PlayerStateClass = ASessionPlayer::StaticClass();", "ASessionChild : public ASessionRules",
            "PlayerStateClass = ASessionSecondPlayer::StaticClass();"
        ];
        foreach (string fragment in expected)
            if (!header.Contains(fragment))
                throw new InvalidDataException($"Missing GameMode declaration '{fragment}'.");
        foreach (string fragment in new[]
        {
            "HUDClass = AOrbitHUD::StaticClass();", "DefaultPawnClass = ASessionPawn::StaticClass();",
            "PlayerControllerClass = ASessionController::StaticClass();",
            "OrbitNative::ConfigurePlayerDefaults(*this, TEXT(\"Orbit.ScriptExport.ASessionPawn\"), TEXT(\"Orbit.ScriptExport.ASessionController\"), ErrorMessage);",
            "Super::InitGame(MapName, Options, ErrorMessage);"
        })
            if (header.Split(fragment).Length != 4)
                throw new InvalidDataException($"Each native GameMode root and OrbitPlayerGameMode must emit '{fragment}' exactly once.");
        if (header != Program.Generate(all.Reverse(), report: false) ||
            header.Split("#include \"GameFramework/GameModeBase.h\"").Length != 2 ||
            header.IndexOf("ASessionSecondPlayer : public", StringComparison.Ordinal) >
            header.IndexOf("AMatchRules : public", StringComparison.Ordinal))
            throw new InvalidDataException("GameMode constructors need complete state, pawn and controller classes.");

        Reject("not included in this export", typeof(ASessionRules), typeof(ASessionState));
        Reject("require a GameMode", typeof(AInvalidGameOwner));
        Reject("PlayerState requires", typeof(AInvalidPlayerSetting));
        Reject("GameState requires", typeof(ANonConcreteStateMode));
        Reject("Pair AGameMode", typeof(AMatchWithBaseState));
        Reject("Pair AGameMode", typeof(ABaseWithMatchState));
        Reject("duplicate UE member", typeof(AReservedGameMember));
        VerifyFrameworkRequests();
        Console.WriteLine("PASS  GameMode and state classes, managed GameInstance, player selection and world queries.");
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int FrameworkQuery(uint mount, nint text, int length, out ulong key);

    private static void VerifyFrameworkRequests()
    {
        var requests = new List<string?>();
        FrameworkQuery query = (uint mount, nint text, int length, out ulong key) =>
        {
            key = 0;
            requests.Add(Marshal.PtrToStringUni(text, length));
            return mount == 17 ? 0 : -1;
        };
        var functions = new nint[ActorWorld.NewManagedObjectSlot + 1];
        functions[^1] = Marshal.GetFunctionPointerForDelegate(query);
        var world = new ActorWorld(17, functions);
        if (world.GetGameMode<ASessionRules>() != null || world.GetGameState<ASessionState>() != null ||
            world.GetPlayerState<ASessionPlayer>() != null || world.GetPlayerState<ASessionPlayer>(4) != null ||
            world.GetGameInstance<USessionInstance>() != null ||
            !requests.SequenceEqual(["framework:mode", "framework:state", "framework:player:0",
                                     "framework:player:4", "framework:instance"]))
            throw new InvalidDataException("An unavailable framework instance must return null.");
        try { world.GetPlayerState<ASessionPlayer>(-1); }
        catch (ArgumentOutOfRangeException) { GC.KeepAlive(query); return; }
        throw new InvalidDataException("A negative PlayerArray index must be rejected.");
    }
}

[UClass(GameState = typeof(ASessionState), PlayerState = typeof(ASessionPlayer))]
public class ASessionRules : AGameModeBase { }
[UClass(PlayerState = typeof(ASessionSecondPlayer))] public sealed class ASessionChild : ASessionRules { }
[UClass] public sealed class ASessionState : AGameStateBase { }
[UClass] public class ASessionPlayer : APlayerState { }
[UClass] public sealed class ASessionSecondPlayer : ASessionPlayer { }
[UClass(GameState = typeof(AMatchBoard))] public sealed class AMatchRules : AGameMode { }
[UClass] public sealed class AMatchBoard : AGameState { }
[UClass] public sealed class USessionInstance : UGameInstance { }
[UClass(DefaultPawn = true)] public sealed class ASessionPawn : APawn { }
[UClass(DefaultPlayerController = true)] public sealed class ASessionController : APlayerController { }
[UClass(GameState = typeof(ASessionState))] public sealed class AInvalidGameOwner : AActor { }
[UClass(PlayerState = typeof(ASessionState))] public sealed class AInvalidPlayerSetting : AGameModeBase { }
[UClass(GameState = typeof(AGameStateBase))] public sealed class ANonConcreteStateMode : AGameModeBase { }
[UClass(GameState = typeof(ASessionState))] public sealed class AMatchWithBaseState : AGameMode { }
[UClass(GameState = typeof(AMatchBoard))] public sealed class ABaseWithMatchState : AGameModeBase { }
[UClass] public sealed class AReservedGameMember : AGameMode
{
    [UProperty(3)] public int PlayerStateClass { get; private set; }
}
#endif
