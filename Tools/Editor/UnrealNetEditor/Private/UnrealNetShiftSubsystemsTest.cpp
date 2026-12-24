#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"

#include "Editor.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "HAL/PlatformMisc.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/GarbageCollection.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftSubsystems
{
constexpr TCHAR StopsKey[] = TEXT("UNREALNET_TEST_SHIFT_SUBSYSTEM_STOPS");

int32 Read(UObject& Object, FName Name)
{
    const auto* Field = FindFProperty<FIntProperty>(Object.GetClass(), Name);
    return Field ? Field->GetPropertyValue_InContainer(&Object) : MIN_int32;
}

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
    FString PriorStops = FPlatformMisc::GetEnvironmentVariable(StopsKey);
    TWeakObjectPtr<UObject> Seen[3];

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
            return Fail(TEXT("Timed out in the ShiftSubsystems PIE test."));
        const FString Stops = FPlatformMisc::GetEnvironmentVariable(StopsKey);
        if (Stage == EStage::Stop)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            const FString Events = Stops.RightChop(PriorStops.Len());
            if ((!PriorStops.IsEmpty() && !Stops.StartsWith(PriorStops, ESearchCase::CaseSensitive)) || Events.Len() != 3 ||
                !Events.Contains(TEXT("W")) || !Events.Contains(TEXT("G")) || !Events.Contains(TEXT("P")))
                return Fail(TEXT("Expected a single OnWorldStop per subsystem. Observed: ") + Events);
            Test.AddInfo(TEXT("Verified ShiftSubsystems Native."));
            return true;
        }
        if (Stops != PriorStops)
            return Fail(TEXT("A subsystem stopped during an active PIE session."));
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return false;
        UClass* Probe = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftSubsystemsProbe"));
        UClass* MapType = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftWorldState"));
        UClass* GameType = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftSessionState"));
        UClass* UserType = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftPlayerScope"));
        if (!Probe || !MapType || !GameType || !UserType || !MapType->IsChildOf<UWorldSubsystem>() ||
            !GameType->IsChildOf<UGameInstanceSubsystem>() || !UserType->IsChildOf<ULocalPlayerSubsystem>())
            return Fail(TEXT("Missing native world, game instance or player subsystem types."));
        TActorIterator<AActor> It(World, Probe);
        if (!It)
            return Fail(TEXT("Missing the ShiftSubsystems probe actor."));
        if (Read(**It, TEXT("SubsystemStage")) == 0)
            return false;
        UGameInstance* Game = World->GetGameInstance();
        ULocalPlayer* Player = Game ? Game->GetFirstGamePlayer() : nullptr;
        if (!Player)
            return Fail(TEXT("The PIE game instance has no local player."));
        struct FScope
        {
            FName Field;
            UClass* Type;
            UObject* Instance;
            UObject* Outer;
            int32 Initial;
        };
        // Read the actual subsystem collections before any managed lookup on this tick.
        const FScope Scopes[] = {
            {TEXT("MapScope"), MapType, World->GetSubsystemBase(MapType), World, 10},
            {TEXT("SessionScope"), GameType, Game->GetSubsystemBase(GameType), Game, 20},
            {TEXT("PlayerScope"), UserType, Player->GetSubsystemBase(UserType), Player, 30}
        };
        const bool bFirst = Stage == EStage::Initial;
        const int32 Total = Invoke(**It, TEXT("AdvanceScopes"), bFirst ? 2 : 4);
        if (Total != (bFirst ? 66 : 87) || Read(**It, TEXT("SubsystemStage")) != (bFirst ? 2 : 3))
            return Fail(FString::Printf(TEXT("Managed subsystem check failed. Result %d."), Total));
        for (int32 Index = 0; Index < 3; ++Index)
        {
            const auto& Scope = Scopes[Index];
            const auto* Field = FindFProperty<FObjectProperty>(Probe, Scope.Field);
            UObject* Item = Scope.Instance;
            if (!IsValid(Item) || Item->GetClass() != Scope.Type || Item->GetOuter() != Scope.Outer ||
                !Field || Field->PropertyClass != Scope.Type || Field->GetObjectPropertyValue_InContainer(*It) != Item ||
                Read(*Item, TEXT("ScopeStarts")) != 1 || Read(*Item, TEXT("StoredUnits")) != Scope.Initial + (bFirst ? 2 : 9))
                return Fail(TEXT("Incorrect native owner, instance, startup count or C# state for ") + Scope.Field.ToString());
            if (bFirst)
            {
                Seen[Index] = Item;
                if (Invoke(*Item, TEXT("AddUnits"), 3) != Scope.Initial + 5 ||
                    Read(*Item, TEXT("StoredUnits")) != Scope.Initial + 5)
                    return Fail(TEXT("UE could not dispatch to the C# subsystem ") + Scope.Field.ToString());
            }
            else if (Seen[Index].Get() != Item)
                return Fail(TEXT("A managed lookup replaced a UE-created subsystem."));
        }
        if (bFirst)
        {
            CollectGarbage(RF_NoFlags, true);
            Stage = EStage::Recheck;
            return false;
        }
        FEndPlayMapCommand().Update();
        Stage = EStage::Stop;
        return false;
    }
};
} // namespace UnrealNetShiftSubsystems

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftSubsystemsTest, "UnrealNet.Editor.ShiftSubsystems",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftSubsystemsTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftSubsystems="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftSubsystems.ps1 in a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (Mode != TEXT("Native") || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftSubsystemsProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftSubsystems.ps1 -Prepared in a clean temporary PowerShiftManaged project."));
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
    UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftSubsystemsProbe"));
    if (!World || World->GetOutermost()->GetName() != MapPath || !IsValid(Type) ||
        !Type->HasAnyClassFlags(CLASS_Native) || !Type->IsChildOf<AActor>() ||
        !World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params))
    {
        AddError(TEXT("Cannot place the ShiftSubsystems actor. Run prepare and rebuild the editor."));
        return false;
    }
    FStartPIECommand(false).Update();
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftSubsystems::FCheck(*this));
    return true;
}

#endif
