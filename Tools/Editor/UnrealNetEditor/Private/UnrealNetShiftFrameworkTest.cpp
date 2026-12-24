#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"

#include "Editor.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "PlayInEditorDataTypes.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftFramework
{
constexpr TCHAR ModePath[] = TEXT("/Script/OrbitBridge.ShiftGameMode");

int32 Invoke(UObject& Object, FName Name, int32 Value)
{
    UFunction* Fn = Object.FindFunction(Name);
    if (!Fn)
        return MIN_int32;
    const auto* Input = FindFProperty<FIntProperty>(Fn, TEXT("Amount"));
    const auto* Output = FindFProperty<FIntProperty>(Fn, TEXT("ReturnValue"));
    if (!Input || !Output)
        return MIN_int32;
    FStructOnScope Args(Fn);
    Input->SetPropertyValue_InContainer(Args.GetStructMemory(), Value);
    Object.ProcessEvent(Fn, Args.GetStructMemory());
    return Output->GetPropertyValue_InContainer(Args.GetStructMemory());
}

class FCheck final : public IAutomationLatentCommand
{
    enum class EStage { Initial, Recheck, Stop };
    FAutomationTestBase& Test;
    EStage Stage = EStage::Initial;
    double Deadline = FPlatformTime::Seconds() + 120.0;
    double BindDeadline = 0.0;

    bool Fail(const FString& Reason)
    {
        Test.AddError(Reason);
        if (GEditor->IsPlaySessionInProgress())
            FEndPlayMapCommand().Update();
        return true;
    }

  public:
    explicit FCheck(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out in the ShiftFramework PIE test."));
        if (Stage == EStage::Stop)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            Test.AddInfo(TEXT("Verified ShiftFramework Native."));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return false;
        UClass* Probe = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftFrameworkProbe"));
        if (!Probe)
            return Fail(TEXT("Missing the native ShiftFramework probe class."));
        TActorIterator<AActor> It(World, Probe);
        const auto* Marker = FindFProperty<FIntProperty>(Probe, TEXT("FrameworkStage"));
        if (!It || !Marker)
            return Fail(TEXT("Missing the ShiftFramework probe in PIE."));
        if (Marker->GetPropertyValue_InContainer(*It) == 0)
            return false;

        UGameInstance* Session = World->GetGameInstance();
        AGameModeBase* Mode = World->GetAuthGameMode();
        AGameStateBase* State = World->GetGameState();
        APlayerController* Controller = World->GetFirstPlayerController();
        if (!Session || Session->GetClass()->GetPathName() != TEXT("/Script/OrbitBridge.ShiftGameInstance"))
            return Fail(TEXT("PIE did not use the per-process ShiftGameInstance override."));
        if (!Mode || Mode->GetClass()->GetPathName() != ModePath ||
            World->GetWorldSettings()->DefaultGameMode.Get() != Mode->GetClass())
            return Fail(TEXT("The PIE GameMode override did not supply the authority game mode."));
        if (!State || !Controller || !Controller->GetPawn() || State->PlayerArray.IsEmpty())
            return false;
        APlayerState* Participant = Controller->GetPlayerState<APlayerState>();
        if (!Participant || State->PlayerArray[0].Get() != Participant || Mode->GameStateClass.Get() != State->GetClass() ||
            Mode->PlayerStateClass.Get() != Participant->GetClass())
            return Fail(TEXT("The configured GameState and PlayerState classes do not match the real player."));
        if (!Controller->IsLocalController() || Mode->PlayerControllerClass.Get() != Controller->GetClass() ||
            Mode->DefaultPawnClass.Get() != Controller->GetPawn()->GetClass() ||
            Controller->GetClass()->GetPathName() != TEXT("/Script/OrbitBridge.ShiftController") ||
            Controller->GetPawn()->GetClass()->GetPathName() != TEXT("/Script/OrbitBridge.ShiftPlayer"))
            return Fail(TEXT("The custom GameMode failed to preserve the original PowerShift controller and pawn."));

        struct FExpected
        {
            FName Field;
            const TCHAR* Path;
            UObject* Instance;
            int32 Initial;
        };
        const FExpected Entries[] = {
            {TEXT("ActiveSession"), TEXT("/Script/OrbitBridge.ShiftGameInstance"), Session, 10},
            {TEXT("ActiveMode"), ModePath, Mode, 20},
            {TEXT("ActiveMatch"), TEXT("/Script/OrbitBridge.ShiftGameState"), State, 30},
            {TEXT("ActiveParticipant"), TEXT("/Script/OrbitBridge.ShiftPlayerState"), Participant, 40}
        };
        const bool bFirst = Stage == EStage::Initial;
        const int32 Total = Invoke(**It, TEXT("CheckFramework"), bFirst ? 2 : 4);
        // BeginPlay ordering varies. Retry only lookups that returned before the first write.
        if (bFirst && Total >= -4 && Total <= -1)
        {
            if (BindDeadline == 0.0)
                BindDeadline = FPlatformTime::Seconds() + 10.0;
            if (FPlatformTime::Seconds() < BindDeadline)
                return false;
        }
        if (Total != (bFirst ? 108 : 156) || Marker->GetPropertyValue_InContainer(*It) != (bFirst ? 2 : 3))
            return Fail(FString::Printf(TEXT("Managed game framework lookup or update failed (%d)."), Total));
        for (const auto& Entry : Entries)
        {
            UObject* Instance = Entry.Instance;
            const auto* Field = FindFProperty<FObjectProperty>(Probe, Entry.Field);
            const auto* Value = FindFProperty<FIntProperty>(Instance->GetClass(), TEXT("FrameworkValue"));
            if (Instance->GetClass()->GetPathName() != Entry.Path || !Field || Field->PropertyClass != Instance->GetClass() ||
                Field->GetObjectPropertyValue_InContainer(*It) != Instance || !Value ||
                Value->GetPropertyValue_InContainer(Instance) != Entry.Initial + (bFirst ? 2 : 14))
                return Fail(TEXT("C# and UE did not share the same framework object and state for ") + Entry.Field.ToString());
            if (bFirst)
            {
                Value->SetPropertyValue_InContainer(Instance, Entry.Initial + 7);
                if (Invoke(*Instance, TEXT("AddPulse"), 3) != Entry.Initial + 10 ||
                    Value->GetPropertyValue_InContainer(Instance) != Entry.Initial + 10)
                    return Fail(TEXT("Reflected write or C# call failed on ") + Entry.Field.ToString());
            }
        }
        if (bFirst)
        {
            Stage = EStage::Recheck;
            return false;
        }
        FEndPlayMapCommand().Update();
        Stage = EStage::Stop;
        return false;
    }
};
} // namespace UnrealNetShiftFramework

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftFrameworkTest, "UnrealNet.Editor.ShiftFramework",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftFrameworkTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftFramework="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftFramework.ps1 in a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (Mode != TEXT("Native") || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftFrameworkProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftFramework.ps1 -Prepared in a clean temporary PowerShiftManaged project."));
        return false;
    }
    constexpr TCHAR MapPath[] = TEXT("/Game/PowerShift/Calibration");
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!World || World->GetOutermost()->GetName() != MapPath)
    {
        const FString File = FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
        World = UEditorLoadingAndSavingUtils::LoadMap(File);
    }
    FActorSpawnParameters Params;
    Params.ObjectFlags = RF_Transient | RF_NonPIEDuplicateTransient | RF_Transactional;
    Params.bCreateActorPackage = false;
    UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftFrameworkProbe"));
    if (!World || World->GetOutermost()->GetName() != MapPath || !IsValid(Type) ||
        !Type->HasAnyClassFlags(CLASS_Native) || !Type->IsChildOf<AActor>() ||
        !World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params))
    {
        AddError(TEXT("Cannot place the ShiftFramework actor. Run prepare and rebuild the editor."));
        return false;
    }
    UClass* Rules = FindObject<UClass>(nullptr, UnrealNetShiftFramework::ModePath);
    if (!Rules || !Rules->IsChildOf<AGameModeBase>())
    {
        AddError(TEXT("Run prepare with the ShiftGameMode source first."));
        return false;
    }
    // The override is applied to the duplicated PIE world only. Never edit the Calibration level settings.
    FRequestPlaySessionParams Request;
    Request.GameModeOverride = Rules;
    Request.bAllowOnlineSubsystem = false;
    if (!GEditor->CheckForPlayerStart())
        FAutomationEditorCommonUtils::SetPlaySessionStartToActiveViewport(Request);
    GEditor->RequestPlaySession(Request);
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftFramework::FCheck(*this));
    return true;
}

#endif
