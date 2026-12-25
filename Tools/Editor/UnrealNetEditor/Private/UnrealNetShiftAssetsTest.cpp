#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/AssetManager.h"
#include "EngineUtils.h"
#include "GameFramework/SaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/ScopeExit.h"
#include "Editor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "GameFramework/Character.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StructOnScope.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftAssets
{
static bool SaveTwice(AActor& Owner)
{
    auto* Method = Owner.FindFunction(TEXT("RecordChallenge"));
    const auto* Profile = FindFProperty<FStrProperty>(Method, TEXT("Profile"));
    const auto* Time = FindFProperty<FIntProperty>(Method, TEXT("Milliseconds"));
    const auto* Runs = FindFProperty<FIntProperty>(Method, TEXT("Runs"));
    const auto* Best = FindFProperty<FIntProperty>(Method, TEXT("Best"));
    const auto* Result = CastField<FBoolProperty>(Method->GetReturnProperty());
    if (!Profile || !Time || !Runs || !Best || !Result) return false;
    const FString Token = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString Slot = TEXT("PowerShift_") + Token;
    if (UGameplayStatics::DoesSaveGameExist(Slot, 0)) return false;
    ON_SCOPE_EXIT
    {
        if (UGameplayStatics::DoesSaveGameExist(Slot, 0)) UGameplayStatics::DeleteGameInSlot(Slot, 0);
    };
    auto Record = [&](int32 Milliseconds, int32 Expected)
    {
        FStructOnScope Frame(Method);
        uint8* Data = Frame.GetStructMemory();
        Profile->SetPropertyValue_InContainer(Data, Token);
        Time->SetPropertyValue_InContainer(Data, Milliseconds);
        Owner.ProcessEvent(Method, Data);
        return Result->GetPropertyValue_InContainer(Data) && Runs->GetPropertyValue_InContainer(Data) == Expected &&
            Best->GetPropertyValue_InContainer(Data) == 12345;
    };
    if (!Record(12345, 1) || !Record(15432, 2)) return false;
    USaveGame* Saved = UGameplayStatics::LoadGameFromSlot(Slot, 0);
    if (!Saved || Saved->GetClass()->GetName() != TEXT("ShiftRecord")) return false;
    const auto* Total = FindFProperty<FIntProperty>(Saved->GetClass(), TEXT("Runs"));
    const auto* RecordTime = FindFProperty<FIntProperty>(Saved->GetClass(), TEXT("BestMs"));
    return Total && RecordTime && Total->GetPropertyValue_InContainer(Saved) == 2 &&
        RecordTime->GetPropertyValue_InContainer(Saved) == 12345 &&
        UGameplayStatics::DeleteGameInSlot(Slot, 0) && !UGameplayStatics::DoesSaveGameExist(Slot, 0);
}

class FCheck final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    bool bSaved = false;
    double Deadline = FPlatformTime::Seconds() + 90;
    bool bStopping = false;

    bool Fail(const FString& Reason)
    {
        Test.AddError(Reason);
        if (GEditor->IsPlaySessionInProgress()) FEndPlayMapCommand().Update();
        return true;
    }
  public:
    explicit FCheck(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline) return Fail(TEXT("Timed out waiting for the Assets probe."));
        if (bStopping)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld) return false;
            Test.AddInfo(TEXT("Verified ShiftAssets Native."));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay()) return false;
        AActor* Rules = nullptr;
        AActor* Sentinel = nullptr;
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            if (It->FindFunction(TEXT("RecordChallenge"))) Rules = *It;
            if (It->GetClass()->GetName() == TEXT("ShiftSentinel")) Sentinel = *It;
        }
        if (!Rules || !Sentinel)
            return World->GetTimeSeconds() < 5 ? false : Fail(TEXT("Missing managed rules or sentinel."));
        if (!bSaved)
        {
            if (!SaveTwice(*Rules)) return Fail(TEXT("Managed save, readback or cleanup failed."));
            bSaved = true;
        }
        auto* System = Sentinel->FindComponentByTag<UActorComponent>(TEXT("ShiftPulse"));
        const FPrimaryAssetId Id(TEXT("ShiftFX"), TEXT("DefaultSystem"));
        auto& Assets = UAssetManager::Get();
        if (!System)
        {
            if (World->GetTimeSeconds() < 5) return false;
            return Fail(FString::Printf(TEXT("No Niagara pulse. Primary asset path '%s'."), *Assets.GetPrimaryAssetPath(Id).ToString()));
        }
        const auto* Asset = FindFProperty<FObjectProperty>(System->GetClass(), TEXT("Asset"));
        auto* Template = Asset ? Asset->GetObjectPropertyValue_InContainer(System) : nullptr;
        if (!System->IsRegistered() || System->GetClass()->GetPathName() != TEXT("/Script/Niagara.NiagaraComponent") ||
            !Template || Assets.GetPrimaryAssetIdForObject(Template) != Id ||
            Assets.GetPrimaryAssetPath(Id) != FSoftObjectPath(Template))
            return Fail(TEXT("The component does not reference the registered primary system."));
        FEndPlayMapCommand().Update();
        bStopping = true;
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftAssetsTest, "UnrealNet.Editor.ShiftAssets",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftAssetsTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftAssets="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftAssets.ps1 in a prepared PowerShift copy."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    if (Mode != TEXT("Native") || GEditor->IsPlaySessionInProgress() || !Project.Contains(TEXT("/out/")) ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftSentinel.cs"))) return false;
    const FString File = FPackageName::LongPackageNameToFilename(TEXT("/Game/PowerShift/Calibration"),
        FPackageName::GetMapPackageExtension());
    if (!UEditorLoadingAndSavingUtils::LoadMap(File)) return false;
    FStartPIECommand(false).Update();
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftAssets::FCheck(*this));
    return true;
}
#endif
