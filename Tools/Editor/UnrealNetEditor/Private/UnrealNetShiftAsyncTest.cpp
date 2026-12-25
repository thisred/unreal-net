#if WITH_DEV_AUTOMATION_TESTS

#include "EngineUtils.h"
#include "Engine/LatentActionManager.h"
#include "Engine/AssetManager.h"
#include "OrbitAsync.h"
#include "UObject/UObjectIterator.h"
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

namespace UnrealNetShiftAsync
{
class FCheck final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    TStrongObjectPtr<UOrbitAsyncAsset> Node;
    TWeakObjectPtr<UOrbitLatentCallback> Original;
    float Restarted = -1;
    bool bSawReplacement = false;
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
        if (FPlatformTime::Seconds() >= Deadline) return Fail(TEXT("Timed out waiting for the Async probe."));
        if (bStopping)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld) return false;
            Test.AddInfo(TEXT("Verified ShiftAsync Native."));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay()) return false;
        const float Now = World->GetTimeSeconds();
        const FPrimaryAssetId Id(TEXT("ShiftFX"), TEXT("DefaultSystem"));
        if (Now > 6) return Fail(TEXT("Timed out waiting for the async asset or the latent continuation."));
        if (!Node.IsValid())
        {
            auto* Failed = UOrbitAsyncAsset::PreloadPrimaryAsset(World, FPrimaryAssetId());
            if (!Failed) return Fail(TEXT("Could not create the failed-load node."));
            Failed->Activate();
            if (!Failed->IsFinished() || Failed->GetResult()) return Fail(TEXT("Expected an empty failed result."));
            Node.Reset(UOrbitAsyncAsset::PreloadPrimaryAsset(World, Id));
            if (!Node.IsValid()) return Fail(TEXT("Could not create the Blueprint preload node."));
            Node->Activate();
        }
        AActor* Sentinel = nullptr;
        for (TActorIterator<ACharacter> It(World); It; ++It)
            if (It->GetClass()->GetName() == TEXT("ShiftSentinel")) Sentinel = *It;
        if (!Sentinel) return false;
        const auto* StageField = FindFProperty<FIntProperty>(Sentinel->GetClass(), TEXT("PulseStage"));
        auto* Restart = Sentinel->FindFunction(TEXT("RestartPulse"));
        if (!StageField || !Restart || Restart->NumParms != 0) return Fail(TEXT("Missing the C# pulse methods."));
        auto* Retained = Sentinel->FindFunction(TEXT("RetainedAssets"));
        if (!Retained || Retained->NumParms != 1 || !CastField<FIntProperty>(Retained->GetReturnProperty()))
            return Fail(TEXT("Missing the managed asset counter."));
        FStructOnScope Values(Retained);
        Sentinel->ProcessEvent(Retained, Values.GetStructMemory());
        const int32 Leases = CastFieldChecked<FIntProperty>(Retained->GetReturnProperty())->GetPropertyValue_InContainer(Values.GetStructMemory());
        const int32 Stage = StageField->GetPropertyValue_InContainer(Sentinel);
        if (Stage < 2) return false;

        auto& Manager = World->GetLatentActionManager();
        TArray<UOrbitLatentCallback*> Pending;
        for (TObjectIterator<UOrbitLatentCallback> It; It; ++It)
            if (It->GetOuter() == World && Manager.GetNumActionsForObject(*It)) Pending.Add(*It);
        if (Restarted < 0)
        {
            if (Leases != 1) return Fail(TEXT("Expected one retained primary asset across the latent wait."));
            if (Stage != 2 || Pending.Num() != 1) return Fail(TEXT("No unique UE latent action on the first pulse."));
            Original = Pending[0];
            Restarted = Now;
            Sentinel->ProcessEvent(Restart, nullptr);
            return false;
        }
        if (Stage == 2)
        {
            bSawReplacement |= Pending.Num() == 1 && Pending[0] != Original.Get();
            return false;
        }
        if (Leases != 0) return Fail(TEXT("The canceled pulse leaked its primary asset lease."));
        if (!bSawReplacement || Stage != 3 || Now - Restarted < .38f || Now - Restarted > 1.2f || Pending.Num())
            return Fail(TEXT("Latent delay cancellation, replacement or completion count failed."));
        if (!Node->IsFinished() || !Node->GetResult() ||
            UAssetManager::Get().GetPrimaryAssetIdForObject(Node->GetResult()) != Id)
            return Fail(TEXT("The Blueprint node returned the wrong primary asset."));
        Node.Reset();
        FEndPlayMapCommand().Update();
        bStopping = true;
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftAsyncTest, "UnrealNet.Editor.ShiftAsync",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftAsyncTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftAsync="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftAsync.ps1 in a prepared PowerShift copy."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    if (Mode != TEXT("Native") || GEditor->IsPlaySessionInProgress() || !Project.Contains(TEXT("/out/")) ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftSentinel.cs"))) return false;
    const FString File = FPackageName::LongPackageNameToFilename(TEXT("/Game/PowerShift/Calibration"),
        FPackageName::GetMapPackageExtension());
    if (!UEditorLoadingAndSavingUtils::LoadMap(File)) return false;
    FStartPIECommand(false).Update();
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftAsync::FCheck(*this));
    return true;
}
#endif
