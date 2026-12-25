#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"

#include "Editor.h"
#include "Components/ActorComponent.h"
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

namespace UnrealNetShiftReplication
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

int32 Read(UObject& Probe, FName Name)
{
    const auto* Field = FindFProperty<FIntProperty>(Probe.GetClass(), Name);
    return Field ? Field->GetPropertyValue_InContainer(&Probe) : MIN_int32;
}

UObject* Reference(AActor& Actor, FName Name)
{
    const auto* Field = FindFProperty<FObjectProperty>(Actor.GetClass(), Name);
    return Field ? Field->GetObjectPropertyValue_InContainer(&Actor) : nullptr;
}

bool Replicated(UObject& Target, FName Name, ELifetimeCondition Condition, FName Notify = NAME_None)
{
    UClass* Type = Target.GetClass();
    Type->SetUpRuntimeReplicationData();
    const auto* Field = FindFProperty<FProperty>(Type, Name);
    if (!Field || !Field->HasAnyPropertyFlags(CPF_Net) || Field->RepNotifyFunc != Notify ||
        Field->HasAnyPropertyFlags(CPF_RepNotify) != !Notify.IsNone())
        return false;
    if (!Notify.IsNone())
    {
        const auto* Fn = Type->FindFunctionByName(Notify);
        if (!Fn || Fn->NumParms != 1 || Fn->GetReturnProperty())
            return false;
        TFieldIterator<FProperty> Param(Fn);
        if (!Param || !Param->IsA<FIntProperty>() || !Param->HasAnyPropertyFlags(CPF_Parm))
            return false;
    }
    TArray<FLifetimeProperty> Props;
    Target.GetLifetimeReplicatedProps(Props);
    return Props.ContainsByPredicate([&](const FLifetimeProperty& Entry)
    {
        return Entry.RepIndex == Field->RepIndex && Entry.Condition == Condition;
    });
}

bool Change(AActor& Target, FName Function, FName Name, int32 Value, int32 Expected)
{
    UFunction* Method = Target.FindFunction(Function);
    if (!Method)
        return false;
    const auto* Input = FindFProperty<FIntProperty>(Method, Name);
    const auto* Result = FindFProperty<FIntProperty>(Method, TEXT("ReturnValue"));
    if (!Input || !Result)
        return false;
    FStructOnScope Args(Method);
    void* Data = Args.GetStructMemory();
    Input->SetPropertyValue_InContainer(Data, Value);
    Target.ProcessEvent(Method, Data);
    Target.ForceNetUpdate();
    return Result->GetPropertyValue_InContainer(Data) == Expected;
}

bool CheckValues(AActor& Target, bool bServer, bool bInitial)
{
    auto* Counter = Cast<UActorComponent>(Reference(Target, TEXT("Counter")));
    UObject* Record = Reference(Target, TEXT("Record"));
    if (!Counter || Counter->GetOwner() != &Target || !Counter->GetIsReplicated() ||
        Counter != Target.GetDefaultSubobjectByName(TEXT("Counter")) ||
        Counter->GetClass()->GetPathName() != TEXT("/Script/OrbitBridge.ShiftCounter") ||
        !IsValid(Record) || Record->GetOuter() != &Target || !Record->IsSupportedForNetworking() ||
        Record->GetClass()->GetPathName() != TEXT("/Script/OrbitBridge.ShiftWallet") ||
        (bServer && (!Target.GetReplicatedComponents().Contains(Counter) || !Target.IsReplicatedSubObjectRegistered(Record))))
        return false;
    const auto* Delta = FindFProperty<FStructProperty>(Target.GetClass(), TEXT("Lines"));
    if (!Delta || !(Delta->Struct->StructFlags & STRUCT_NetDeltaSerializeNative) ||
        !Replicated(Target, TEXT("Summary"), COND_None) || !Replicated(Target, TEXT("Lines"), COND_None) ||
        !Replicated(Target, TEXT("Score"), COND_None, TEXT("OnRep_Score")) ||
        !Replicated(Target, TEXT("Record"), COND_None) || !Replicated(Target, TEXT("OthersOnly"), COND_SkipOwner) ||
        !Replicated(Target, TEXT("OpeningValue"), COND_InitialOnly) || !Replicated(Target, TEXT("OwnerCode"), COND_OwnerOnly) ||
        !Replicated(*Counter, TEXT("Units"), COND_None, TEXT("OnRep_Units")) ||
        !Replicated(*Record, TEXT("Balance"), COND_None, TEXT("OnRep_Balance")))
        return false;

    const int32 Offset = bInitial ? 10 : 30;
    const int32 Count = bServer ? 0 : (bInitial ? 1 : 2);
    const auto Matches = [=](UObject& Object, FName Field, int32 Default)
    {
        const int32 Previous = bServer ? 0 : (bInitial ? Default : 10 + Default);
        return Read(Object, Field) == Offset + Default && Read(Object, TEXT("Notices")) == Count &&
               Read(Object, TEXT("LastOld")) == Previous;
    };
    return Matches(Target, TEXT("Score"), 3) && Matches(*Counter, TEXT("Units"), 4) &&
           Matches(*Record, TEXT("Balance"), 5) && Read(Target, TEXT("OthersOnly")) == (bServer ? Offset + 6 : 0) &&
           Read(Target, TEXT("OpeningValue")) == (bServer ? Offset + 7 : 17) &&
           Read(Target, TEXT("OwnerCode")) == Offset + 8;
}

FString State(AActor* Target)
{
    if (!IsValid(Target))
        return TEXT("absent");
    const auto Describe = [](UObject* Object, FName Name) -> FString
    {
        if (!IsValid(Object))
            return TEXT("absent");
        return FString::Printf(TEXT("%d (old %d, count %d)"), Read(*Object, Name),
                               Read(*Object, TEXT("LastOld")), Read(*Object, TEXT("Notices")));
    };
    return FString::Printf(TEXT("step %d, score %s, counter %s, record %s, conditions %d/%d/%d"),
        Read(*Target, TEXT("RepStep")), *Describe(Target, TEXT("Score")),
        *Describe(Reference(*Target, TEXT("Counter")), TEXT("Units")),
        *Describe(Reference(*Target, TEXT("Record")), TEXT("Balance")),
        Read(*Target, TEXT("OthersOnly")), Read(*Target, TEXT("OpeningValue")), Read(*Target, TEXT("OwnerCode")));
}

class FCheck final : public IAutomationLatentCommand
{
    enum class EStep { Register, Connect, Initial, Changed, Removed, Stop };
    FAutomationTestBase& Test;
    EStep Step = EStep::Register;
    TStrongObjectPtr<UClass> ActorClass;
    TWeakObjectPtr<AActor> Server;
    TWeakObjectPtr<AActor> Client;
    TWeakObjectPtr<UObject> ServerRecord;
    TWeakObjectPtr<UObject> ClientRecord;
    double Deadline = FPlatformTime::Seconds() + 120.0;

    bool Fail(const FString& Reason)
    {
        Test.AddError(FString::Printf(TEXT("ShiftReplication step %d. %s Server %s. Client %s."),
                                      int32(Step), *Reason, *State(Server.Get()), *State(Client.Get())));
        if (GEditor->IsPlaySessionInProgress())
            FEndPlayMapCommand().Update();
        return true;
    }

  public:
    explicit FCheck(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out."));
        if (Step == EStep::Register)
        {
            ActorClass.Reset(FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftReplicationProbe")));
            if (!ActorClass.IsValid() || !ActorClass->HasAnyClassFlags(CLASS_Native) || !ActorClass->IsChildOf<AActor>())
                return Fail(TEXT("Missing the prepared network actor."));
            auto* Defaults = ActorClass->GetDefaultObject<AActor>();
            auto* Counter = Cast<UActorComponent>(Reference(*Defaults, TEXT("Counter")));
            if (!Defaults->GetIsReplicated() || !Defaults->IsUsingRegisteredSubObjectList() ||
                !Counter || !Counter->GetIsReplicated() || Reference(*Defaults, TEXT("Record")))
                return Fail(TEXT("The CDO or default component lacks native replication defaults."));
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
            Test.AddInfo(TEXT("Verified ShiftReplication Native."));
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
            Step = EStep::Initial;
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
            return Fail(TEXT("Expected one remote replica of the prepared actor."));
        const int32 ServerStep = Read(*Server.Get(), TEXT("RepStep"));
        const int32 ClientStep = Read(*Client.Get(), TEXT("RepStep"));
        if (ServerStep < 0 || ClientStep < 0)
            return Fail(TEXT("C# rejected the initial defaults, conditions or RepNotify old values."));
        if (Step == EStep::Initial || Step == EStep::Changed)
        {
            const bool bInitial = Step == EStep::Initial;
            if (ClientStep != (bInitial ? 4 : 6))
                return false;
            if (ServerStep != (bInitial ? 1 : 3) || Client->GetOwner() != LocalPC ||
                !CheckValues(*Server.Get(), true, bInitial) || !CheckValues(*Client.Get(), false, bInitial))
                return Fail(TEXT("Incorrect component, subobject, condition or previous value."));
            if (bInitial)
            {
                ServerRecord = Reference(*Server.Get(), TEXT("Record"));
                ClientRecord = Reference(*Client.Get(), TEXT("Record"));
                if (ServerRecord.Get() == ClientRecord.Get() ||
                    !Change(*Server.Get(), TEXT("AdvanceLedger"), TEXT("Offset"), 30, 102))
                    return Fail(TEXT("The two worlds shared a record or failed to advance its values."));
                Step = EStep::Changed;
            }
            else
            {
                if (ServerRecord.Get() != Reference(*Server.Get(), TEXT("Record")) ||
                    ClientRecord.Get() != Reference(*Client.Get(), TEXT("Record")))
                    return Fail(TEXT("Updating the payload replaced a live replicated subobject."));
                if (!Change(*Server.Get(), TEXT("RemoveWallet"), TEXT("Marker"), 99, 99) ||
                    Reference(*Server.Get(), TEXT("Record")) ||
                    (ServerRecord.IsValid() && Server->IsReplicatedSubObjectRegistered(ServerRecord.Get())))
                    return Fail(TEXT("The authoritative actor retained the removed subobject or its registration."));
                Step = EStep::Removed;
            }
            return false;
        }
        if (ClientStep != 8)
            return false;
        if (ServerStep != 5 || Reference(*Client.Get(), TEXT("Record")) ||
            Read(*Client.Get(), TEXT("OwnerCode")) != 99 || Read(*Client.Get(), TEXT("OpeningValue")) != 17 ||
            Read(*Client.Get(), TEXT("OthersOnly")) != 0)
            return Fail(TEXT("Removal did not propagate to the remote owner with the original field conditions."));
        FEndPlayMapCommand().Update();
        Step = EStep::Stop;
        return false;
    }
};
} // namespace UnrealNetShiftReplication

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftReplicationTest, "UnrealNet.Editor.ShiftReplication",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftReplicationTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftReplication="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftReplication.ps1 in a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (Mode != TEXT("Native") || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftReplicationProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftReplication.ps1 -Prepared in a clean temporary PowerShiftManaged project."));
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
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftReplication::FCheck(*this));
    return true;
}

#endif
