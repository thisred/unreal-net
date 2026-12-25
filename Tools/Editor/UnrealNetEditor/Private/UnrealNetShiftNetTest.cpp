#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetReflection.h"

#include "Camera/CameraActor.h"
#include "Engine/StaticMeshActor.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/CoreNet.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftNet
{
void StartPair()
{
    // RequestPlaySession makes its own copy. Do not mutate or save the editor's settings CDO.
    auto* Settings = NewObject<ULevelEditorPlaySettings>(GetTransientPackage(), NAME_None, RF_Transient);
    Settings->SetRunUnderOneProcess(true);
    Settings->SetPlayNetMode(EPlayNetMode::PIE_ListenServer);
    Settings->SetPlayNumberOfClients(2);
    Settings->SetServerPort(0);
    Settings->bLaunchSeparateServer = false;
    Settings->EnableGameSound = false;
    FRequestPlaySessionParams Request;
    Request.EditorPlaySettings = Settings;
    Request.SessionDestination = EPlaySessionDestinationType::InProcess;
    Request.WorldType = EPlaySessionWorldType::PlayInEditor;
    Request.bAllowOnlineSubsystem = false;
    if (!GEditor->CheckForPlayerStart())
        FAutomationEditorCommonUtils::SetPlaySessionStartToActiveViewport(Request);
    GEditor->RequestPlaySession(Request);
}

int32 Read(AActor& Probe, FName Name)
{
    const auto* Field = FindFProperty<FIntProperty>(Probe.GetClass(), Name);
    return Field ? Field->GetPropertyValue_InContainer(&Probe) : MIN_int32;
}

bool CheckSchema(UClass* Type)
{
    if (!IsValid(Type) || !Type->IsChildOf<ACameraActor>() ||
        !Type->GetDefaultObject<ACameraActor>()->GetCameraComponent())
        return false;
    Type->SetUpRuntimeReplicationData();
    const auto* CDO = Type->GetDefaultObject<AActor>();
    const auto* Token = FindFProperty<FIntProperty>(Type, TEXT("RoundToken"));
    const auto* Score = FindFProperty<FIntProperty>(Type, TEXT("Score"));
    if (!CDO || !CDO->GetIsReplicated() || !Token || !Score || !Token->HasAnyPropertyFlags(CPF_Net) ||
        Token->HasAnyPropertyFlags(CPF_RepNotify) || !Score->HasAllPropertyFlags(CPF_Net | CPF_RepNotify) ||
        Score->RepNotifyFunc != TEXT("OnRep_Score") || !Type->FindFunctionByName(Score->RepNotifyFunc) ||
        Score->RepIndex == Token->RepIndex)
        return false;
    TArray<FLifetimeProperty> Props;
    CDO->GetLifetimeReplicatedProps(Props);
    const auto* Observer = FindFProperty<FIntProperty>(Type, TEXT("ObserverToken"));
    const auto Registered = [&Props](uint16 Index, ELifetimeCondition Condition)
    {
        return Props.ContainsByPredicate([Index, Condition](const FLifetimeProperty& Entry)
        {
            return Entry.RepIndex == Index && Entry.Condition == Condition;
        });
    };
    if (!Observer || !Registered(Observer->RepIndex, COND_SkipOwner) ||
        !Registered(Token->RepIndex, COND_OwnerOnly) || !Registered(Score->RepIndex, COND_None))
        return false;
    for (const TCHAR* Name : {TEXT("RpcStage"), TEXT("NotifyCount"), TEXT("ClientReceipt"), TEXT("BroadcastReceipt")})
    {
        const auto* Local = FindFProperty<FIntProperty>(Type, Name);
        if (!Local || Local->HasAnyPropertyFlags(CPF_Net))
            return false;
    }
    const auto RPC = [Type](FName Name, EFunctionFlags Route, int32 Count)
    {
        const auto* Fn = Type->FindFunctionByName(Name);
        return Fn && Fn->NumParms == Count && Fn->HasAllFunctionFlags(FUNC_Net | FUNC_NetReliable) &&
               (Fn->FunctionFlags & (FUNC_NetServer | FUNC_NetClient | FUNC_NetMulticast)) == Route;
    };
    return RPC(TEXT("SubmitScore"), FUNC_NetServer, 2) && RPC(TEXT("ConfirmScore"), FUNC_NetServer, 1) &&
           RPC(TEXT("ReplyScore"), FUNC_NetClient, 1) && RPC(TEXT("BroadcastScore"), FUNC_NetMulticast, 1);
}

UClass* Resolve(const FString& Mode, FString& Error)
{
    if (Mode == TEXT("Native"))
        return FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftNetProbe"));
    constexpr TCHAR Managed[] = TEXT("PowerShiftManaged.AShiftNetProbe");
    UClass* Parent = FUnrealNetReflection::Find(Managed);
    if (Mode == TEXT("Dynamic"))
    {
        UClass* Mesh = FUnrealNetReflection::Find(TEXT("PowerShiftManaged.AShiftNetMesh"));
        if (!Mesh || !Mesh->IsChildOf<AStaticMeshActor>() || Mesh->HasAnyClassFlags(CLASS_Native) ||
            !Mesh->GetDefaultObject<AStaticMeshActor>()->GetStaticMeshComponent())
        {
            Error = TEXT("The C# mesh did not retain its native mesh component.");
            return nullptr;
        }
        if (!FUnrealNetActions::Succeeded() || !Parent || Parent->GetOutermost() != GetTransientPackage() ||
            !CheckSchema(Parent))
        {
            Error = TEXT("The unsaved C# actor did not register its network schema.");
            return nullptr;
        }
        // The net driver needs a stable class path. Do not create or rebuild a native probe.
        if (!FUnrealNetReflection::Persist(TEXT("AShiftNetProbe"), Error))
            return nullptr;
        Parent = FUnrealNetReflection::Find(Managed);
    }
    auto* BP = LoadObject<UBlueprint>(nullptr, TEXT("/Game/UnrealNet/BP_ShiftNetProbe.BP_ShiftNetProbe"));
    if (!Parent || Parent->GetOutermost()->GetName() != TEXT("/Game/UnrealNet/Generated/CS_ShiftNetProbe") ||
        !BP || BP->Status == BS_Error || !BP->GeneratedClass || BP->GeneratedClass->GetSuperClass() != Parent ||
        !CheckSchema(Parent) || !CheckSchema(BP->GeneratedClass))
    {
        Error = TEXT("The saved C# class or its user Blueprint lost its network schema.");
        return nullptr;
    }
    return Mode == TEXT("Dynamic") ? Parent : BP->GeneratedClass.Get();
}

FString State(AActor* Target)
{
    if (!IsValid(Target))
        return TEXT("absent");
    return FString::Printf(TEXT("stage %d, token %d, score %d, notifies %d, client %d, multicast %d"),
                           Read(*Target, TEXT("RpcStage")), Read(*Target, TEXT("RoundToken")),
                           Read(*Target, TEXT("Score")), Read(*Target, TEXT("NotifyCount")),
                           Read(*Target, TEXT("ClientReceipt")), Read(*Target, TEXT("BroadcastReceipt")));
}

class FCheck final : public IAutomationLatentCommand
{
    enum class EStep { Register, Connect, Exchange, Stop };
    FAutomationTestBase& Test;
    FString Mode;
    EStep Step = EStep::Register;
    TStrongObjectPtr<UClass> ActorClass;
    TWeakObjectPtr<AActor> Server;
    TWeakObjectPtr<AActor> Client;
    double Deadline = FPlatformTime::Seconds() + 120.0;

    bool Fail(const FString& Reason)
    {
        Test.AddError(FString::Printf(TEXT("ShiftNet %s step %d. %s Server %s. Client %s."),
                                      *Mode, int32(Step), *Reason, *State(Server.Get()), *State(Client.Get())));
        if (GEditor->IsPlaySessionInProgress())
            FEndPlayMapCommand().Update();
        return true;
    }

  public:
    FCheck(FAutomationTestBase& InTest, FString InMode) : Test(InTest), Mode(MoveTemp(InMode)) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out."));
        if (Step == EStep::Register)
        {
            if (FUnrealNetActions::IsBusy())
                return false;
            FString Error;
            ActorClass.Reset(Resolve(Mode, Error));
            if (!ActorClass.IsValid() || ActorClass->HasAnyClassFlags(CLASS_Native) != (Mode == TEXT("Native")) ||
                !CheckSchema(ActorClass.Get()))
                return Fail(Error.IsEmpty() ? TEXT("Missing or invalid network actor.") : Error);
            StartPair();
            Step = EStep::Connect;
            Deadline = FPlatformTime::Seconds() + 90.0;
            return false;
        }
        if (Step == EStep::Stop)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            if (Server.IsValid() || Client.IsValid())
                return Fail(TEXT("A network actor survived PIE teardown."));
            Test.AddInfo(FString::Printf(TEXT("Verified ShiftNet %s."), *Mode));
            return true;
        }

        UWorld* Listen = nullptr;
        UWorld* Remote = nullptr;
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
        {
            UWorld* Current = Context.World();
            if (Context.WorldType != EWorldType::PIE || !IsValid(Current) || Current->bIsTearingDown ||
                !Current->HasBegunPlay() || !Current->GetMapName().EndsWith(TEXT("Calibration")))
                continue;
            if (Current->GetNetMode() == NM_ListenServer)
                Listen = Current;
            else if (Current->GetNetMode() == NM_Client)
                Remote = Current;
        }
        if (!Listen || !Remote || !Remote->GetGameInstance())
            return Step == EStep::Connect ? false : Fail(TEXT("A connected PIE world was lost."));
        auto* LocalPC = Remote->GetGameInstance()->GetFirstLocalPlayerController(Remote);
        APlayerController* OwnerPC = nullptr;
        for (TActorIterator<APlayerController> It(Listen); It; ++It)
            if (!It->IsLocalController() && It->GetNetConnection())
                OwnerPC = *It;
        if (!OwnerPC || !IsValid(LocalPC) || !LocalPC->IsLocalController() || LocalPC->HasAuthority())
            return Step == EStep::Connect ? false : Fail(TEXT("The remote player's connection was lost."));

        if (Step == EStep::Connect)
        {
            FActorSpawnParameters Params;
            Params.Owner = OwnerPC;
            Params.ObjectFlags = RF_Transient;
            Server = Listen->SpawnActor<AActor>(ActorClass.Get(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
            if (!Server.IsValid() || !Server->HasAuthority() || !Server->GetIsReplicated() || Server->GetOwner() != OwnerPC)
                return Fail(TEXT("The listen server failed to spawn a replicated actor owned by the remote player."));
            Server->bAlwaysRelevant = true;
            Server->SetNetUpdateFrequency(60.f);
            Server->ForceNetUpdate();
            Step = EStep::Exchange;
            Deadline = FPlatformTime::Seconds() + 40.0;
            return false;
        }

        if (!Server.IsValid() || Server->GetWorld() != Listen || Server->GetOwner() != OwnerPC)
            return Fail(TEXT("The authoritative actor was lost."));
        // Only the server spawns. A client instance can only arrive over the network.
        TActorIterator<AActor> Replicas(Remote, ActorClass.Get());
        if (!Replicas)
            return false;
        Client = *Replicas;
        ++Replicas;
        if (Replicas || !Client.IsValid() || Client->GetWorld() != Remote || Client->HasAuthority() ||
            Client->GetClass() != ActorClass.Get() || !Client->GetIsReplicated())
            return Fail(TEXT("Expected one remote replica of the chosen native or Blueprint actor."));
        const int32 ServerStep = Read(*Server.Get(), TEXT("RpcStage"));
        const int32 ClientStep = Read(*Client.Get(), TEXT("RpcStage"));
        if (ServerStep < 0 || ClientStep < 0)
            return Fail(TEXT("C# rejected an out-of-order notification or a misrouted RPC."));
        if (ServerStep != 6 || ClientStep != 5)
            return false;
        for (AActor* Actor : {Server.Get(), Client.Get()})
            if (Read(*Actor, TEXT("RoundToken")) != 26 || Read(*Actor, TEXT("Score")) != 41 ||
                Read(*Actor, TEXT("BroadcastReceipt")) != 60)
                return Fail(TEXT("Replicated fields or multicast values diverged."));
        if (Read(*Server.Get(), TEXT("ObserverToken")) != 71 || Read(*Client.Get(), TEXT("ObserverToken")) != 0)
            return Fail(TEXT("SkipOwner sent a server-only observation to the owning player."));
        if (Client->GetOwner() != LocalPC || Read(*Server.Get(), TEXT("NotifyCount")) != 0 ||
            Read(*Client.Get(), TEXT("NotifyCount")) != 2 || Read(*Server.Get(), TEXT("ClientReceipt")) != 0 ||
            Read(*Client.Get(), TEXT("ClientReceipt")) != 52)
            return Fail(TEXT("The owner, RepNotify count or client-only delivery was incorrect."));
        FEndPlayMapCommand().Update();
        Step = EStep::Stop;
        return false;
    }
};
} // namespace UnrealNetShiftNet

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftNetTest, "UnrealNet.Editor.ShiftNet",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftNetTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftNet="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftNet.ps1 in a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if ((Mode != TEXT("Native") && Mode != TEXT("Dynamic") && Mode != TEXT("Reopen")) || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftNetProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftNet.ps1 in a clean temporary PowerShiftManaged project."));
        return false;
    }
    constexpr TCHAR MapPath[] = TEXT("/Game/PowerShift/Calibration");
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!World || World->GetOutermost()->GetName() != MapPath)
    {
        const FString File = FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
        World = UEditorLoadingAndSavingUtils::LoadMap(File);
    }
    if (!World || World->GetOutermost()->GetName() != MapPath || !GEditor->bAllowMultiplePIEWorlds)
    {
        AddError(TEXT("A Calibration map and same-process multi-world PIE support are required."));
        return false;
    }
    if (Mode == TEXT("Dynamic") &&
        (FPackageName::DoesPackageExist(TEXT("/Game/UnrealNet/Generated/CS_ShiftNetProbe")) ||
         FPackageName::DoesPackageExist(TEXT("/Game/UnrealNet/BP_ShiftNetProbe")) ||
         !FUnrealNetActions::Start(TEXT("compile"))))
    {
        AddError(TEXT("Could not start a fresh dynamic network probe."));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftNet::FCheck(*this, Mode));
    return true;
}

#endif
