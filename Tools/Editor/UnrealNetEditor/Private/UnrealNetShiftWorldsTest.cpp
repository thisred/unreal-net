#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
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
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftWorlds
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

int32 Adjust(AActor& Probe, int32 Delta)
{
    UFunction* Function = Probe.FindFunction(TEXT("AdjustPoints"));
    if (!Function)
        return MIN_int32;
    const auto* Input = FindFProperty<FIntProperty>(Function, TEXT("Delta"));
    const auto* Result = FindFProperty<FIntProperty>(Function, TEXT("ReturnValue"));
    if (!Input || !Result)
        return MIN_int32;
    FStructOnScope Args(Function);
    void* Data = Args.GetStructMemory();
    Input->SetPropertyValue_InContainer(Data, Delta);
    Probe.ProcessEvent(Function, Data);
    return Result->GetPropertyValue_InContainer(Data);
}

class FCheck final : public IAutomationLatentCommand
{
    enum class EStep { Connect, FirstTicks, Changed, Stop };
    FAutomationTestBase& Test;
    EStep Step = EStep::Connect;
    int32 Round = 1;
    int32 InitialTicks[2] = {};
    TWeakObjectPtr<AActor> Probes[2];
    double Deadline = FPlatformTime::Seconds() + 120.0;

    bool Fail(const FString& Reason)
    {
        Test.AddError(FString::Printf(TEXT("PIE round %d, stage %d. %s"), Round, int32(Step), *Reason));
        if (GEditor->IsPlaySessionInProgress())
            FEndPlayMapCommand().Update();
        return true;
    }

  public:
    explicit FCheck(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out waiting for the two managed PIE worlds."));

        // PlayWorld points at only one context and may change during client travel.
        UWorld* Worlds[2] = {};
        int32 Count = 0;
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
        {
            if (Context.WorldType != EWorldType::PIE)
                continue;
            ++Count;
            UWorld* Current = Context.World();
            if (Step == EStep::Stop || !IsValid(Current) || Current->bIsTearingDown || !Current->HasBegunPlay() ||
                !Current->GetMapName().EndsWith(TEXT("Calibration")) || !Current->GetGameInstance())
                continue;
            const ENetMode Mode = Current->GetNetMode();
            if (Mode != NM_ListenServer && Mode != NM_Client)
                continue;
            auto* PC = Current->GetGameInstance()->GetFirstLocalPlayerController(Current);
            if (!IsValid(PC) || !PC->IsLocalController() || PC->HasAuthority() != (Mode == NM_ListenServer))
                continue;
            Worlds[Mode == NM_ListenServer ? 0 : 1] = Current;
        }

        if (Step == EStep::Stop)
        {
            if (Count || GEditor->PlayWorld || GEditor->IsPlaySessionInProgress())
                return false;
            if (Probes[0].IsValid() || Probes[1].IsValid())
                return Fail(TEXT("PIE retained a probe after its world was torn down."));
            if (Round == 2)
            {
                Test.AddInfo(TEXT("Verified ShiftWorlds Native."));
                return true;
            }
            ++Round;
            Step = EStep::Connect;
            Deadline = FPlatformTime::Seconds() + 120.0;
            StartPair();
            return false;
        }

        if (Count > 2)
            return Fail(TEXT("Expected only one listen server and one client."));
        if (Count != 2 || !Worlds[0] || !Worlds[1])
            return Step == EStep::Connect ? false : Fail(TEXT("A connected PIE peer was lost."));
        if (Step == EStep::Connect)
        {
            UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftWorldsProbe"));
            if (!Type || !Type->HasAnyClassFlags(CLASS_Native) || !Type->IsChildOf<AActor>())
                return Fail(TEXT("Missing the prepared native ShiftWorldsProbe class."));
            // Use local, nonreplicated instances to prevent a network update from hiding a dispatch error.
            FActorSpawnParameters Params;
            Params.ObjectFlags = RF_Transient;
            for (int32 Index = 0; Index < 2; ++Index)
            {
                auto* Probe = Worlds[Index]->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params);
                if (!Probe || Probe->GetIsReplicated() || Probe->GetWorld() != Worlds[Index])
                    return Fail(TEXT("Cannot create independent probes in both worlds."));
                Probes[Index] = Probe;
            }
            Step = EStep::FirstTicks;
            return false;
        }

        constexpr int32 Deltas[2] = {11, 29};
        for (int32 Index = 0; Index < 2; ++Index)
        {
            auto* Probe = Probes[Index].Get();
            if (!Probe || Probe->GetWorld() != Worlds[Index])
                return Fail(TEXT("Probe was destroyed or looked up in the wrong world."));
            const int32 Role = Read(*Probe, TEXT("PeerRole"));
            const int32 Ticks = Read(*Probe, TEXT("WorldTicks"));
            if (Role < 0 || Ticks < 0 || (Role && Role != Index + 1))
                return Fail(FString::Printf(TEXT("Peer %d reported role %d and %d ticks."), Index, Role, Ticks));
            const bool bInitial = Step == EStep::FirstTicks;
            if (!Role || Ticks < (bInitial ? 2 : InitialTicks[Index] + 2))
                return false;
            const int32 Expected = 100 * Role + Round + (bInitial ? 0 : Deltas[Index]);
            const int32 Points = Read(*Probe, TEXT("WorldPoints"));
            if (Points != Expected)
                return Fail(FString::Printf(TEXT("Peer %d points %d, expected %d."), Index, Points, Expected));
            if (bInitial)
                InitialTicks[Index] = Ticks;
        }

        if (Step == EStep::FirstTicks)
        {
            // Alternate calls to catch a sticky current-world selection or shared static state.
            const int32 Server = Adjust(*Probes[0].Get(), Deltas[0]);
            const int32 Client = Adjust(*Probes[1].Get(), Deltas[1]);
            const int32 Again = Adjust(*Probes[0].Get(), 0);
            if (Server != 100 + Round + Deltas[0] || Client != 200 + Round + Deltas[1] || Again != Server)
                return Fail(FString::Printf(TEXT("Cross-world call or foreign handle leak. Results %d, %d, %d."),
                                            Server, Client, Again));
            Step = EStep::Changed;
            return false;
        }
        FEndPlayMapCommand().Update();
        Step = EStep::Stop;
        return false;
    }
};
} // namespace UnrealNetShiftWorlds

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftWorldsTest, "UnrealNet.Editor.ShiftWorlds",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftWorldsTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftWorlds="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftWorlds.ps1 in a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (Mode != TEXT("Native") || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftWorldsProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftWorlds.ps1 -Prepared in a clean temporary PowerShiftManaged project."));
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
    UnrealNetShiftWorlds::StartPair();
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftWorlds::FCheck(*this));
    return true;
}

#endif
