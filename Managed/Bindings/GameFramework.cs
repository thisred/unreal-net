using System.Globalization;

namespace Orbit.Bindings;

/// <summary>Server-only rules. Select the generated class in Game Maps Settings or a map override.</summary>
[NativeActorBase("GameFramework/GameModeBase.h", "GameState", "GameStateClass", "PlayerStateClass",
    "DefaultPawnClass", "PlayerControllerClass", "HUDClass", "SpectatorClass", "GameSessionClass", "GameSession",
    "InitGame", "InitGameState", "StartPlay", "Login", "PostLogin", "Logout", "RestartPlayer", "ChangeName",
    "OptionsString", "bUseSeamlessTravel", "bStartPlayersAsSpectators", "bPauseable")]
public abstract class AGameModeBase : AActor { }

/// <summary>Match-based rules. Use a matching AGameState subclass.</summary>
[NativeActorBase("GameFramework/GameMode.h", "MatchState", "GetMatchState", "StartMatch", "EndMatch",
    "RestartGame", "NumPlayers", "NumBots", "NumSpectators", "MinRespawnDelay", "bDelayedStart")]
public abstract class AGameMode : AGameModeBase { }

/// <summary>Server and client game state for AGameModeBase.</summary>
[NativeActorBase("GameFramework/GameStateBase.h", "GameModeClass", "AuthorityGameMode", "SpectatorClass",
    "PlayerArray", "AddPlayerState", "RemovePlayerState", "HandleBeginPlay", "GetServerWorldTimeSeconds",
    "bReplicatedHasBegunPlay", "ServerWorldTimeSecondsDelta", "ServerWorldTimeSecondsUpdateFrequency")]
public abstract class AGameStateBase : AActor { }

/// <summary>Match-based state for AGameMode.</summary>
[NativeActorBase("GameFramework/GameState.h", "MatchState", "PreviousMatchState", "ElapsedTime",
    "GetMatchState", "SetMatchState", "OnRep_MatchState", "OnRep_ElapsedTime")]
public abstract class AGameState : AGameStateBase { }

/// <summary>UE creates one PlayerState for each participating player.</summary>
[NativeActorBase("GameFramework/PlayerState.h", "Score", "PlayerId", "CompressedPing", "PlayerNamePrivate",
    "StartTime", "UniqueId", "PawnPrivate", "bIsSpectator", "bOnlySpectator", "bIsABot", "bIsInactive",
    "GetPlayerName", "SetPlayerName", "GetScore", "SetScore", "GetPlayerId", "SetPlayerId", "GetPawn",
    "OnRep_Score", "OnRep_PlayerId", "OnRep_PlayerName", "OnRep_UniqueId", "CopyProperties", "OverrideWith")]
public abstract class APlayerState : AActor { }

/// <summary>UE owns the instance configured by GameInstanceClass. Retrieve it from the current world.</summary>
[NativeObjectBase("Engine/GameInstance.h")]
public abstract class UGameInstance : UObject { }

public sealed unsafe partial class ActorWorld
{
    /// <summary>Returns the active managed GameInstance, or null for a different or unbound class.</summary>
    public T? GetGameInstance<T>() where T : UGameInstance =>
        GetObjectProxy<UObject>(FrameworkKey("framework:instance")) as T;

    /// <summary>Returns the bound authority GameMode. Remote clients have no GameMode.</summary>
    public T? GetGameMode<T>() where T : AGameModeBase => FrameworkActor<T>("framework:mode");

    /// <summary>Returns the bound game state when available, including on clients.</summary>
    public T? GetGameState<T>() where T : AGameStateBase => FrameworkActor<T>("framework:state");

    /// <summary>Looks up the bound PlayerState by its current index in GameState.PlayerArray.</summary>
    public T? GetPlayerState<T>(int playerIndex = 0) where T : APlayerState
    {
        ArgumentOutOfRangeException.ThrowIfNegative(playerIndex);
        return FrameworkActor<T>(playerIndex == 0 ? "framework:player:0" :
            "framework:player:" + playerIndex.ToString(CultureInfo.InvariantCulture));
    }

    private T? FrameworkActor<T>(string request) where T : AActor
    {
        ulong key = FrameworkKey(request);
        return key != 0 && ActorScripts?.GetValueOrDefault(key) is T { Access.Enabled: true } actor ? actor : null;
    }

    private ulong FrameworkKey(string request)
    {
        var query = (delegate* unmanaged[Cdecl]<uint, char*, int, ulong*, int>)Function(NewManagedObjectSlot, recoverySafe: true);
        ulong key;
        fixed (char* text = request)
            AActor.Check(query(_mount, text, request.Length, &key));
        return key;
    }
}
