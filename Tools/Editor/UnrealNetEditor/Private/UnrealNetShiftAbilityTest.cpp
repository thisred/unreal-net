#if WITH_DEV_AUTOMATION_TESTS

#include "EngineUtils.h"
#include "GameplayTagContainer.h"
#include "Components/SkeletalMeshComponent.h"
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

namespace UnrealNetShiftAbility
{
class FCheck final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    float First = -1;
    bool bEchoed = false;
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
        if (FPlatformTime::Seconds() >= Deadline) return Fail(TEXT("Timed out waiting for the Ability probe."));
        if (bStopping)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld) return false;
            Test.AddInfo(TEXT("Verified ShiftAbility Native."));
            return true;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay()) return false;
        UClass* Type = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftSentinel"));
        if (!Type) return Fail(TEXT("Missing the sentinel class."));
        ACharacter* Pawn = nullptr;
        for (TActorIterator<ACharacter> It(World, Type); It; ++It) Pawn = *It;
        const float Now = World->GetTimeSeconds();
        if (Now > 8) return Fail(TEXT("No complete cycle of the C# scan ability."));
        if (!Pawn) return false;
        auto* Count = FindFProperty<FIntProperty>(Type, TEXT("ScanCount"));
        UFunction* Activate = Pawn->FindFunction(TEXT("TryScan"));
        auto* Result = Activate ? CastField<FBoolProperty>(Activate->GetReturnProperty()) : nullptr;
        auto* System = Pawn->FindComponentByTag<UActorComponent>(TEXT("ShiftAbilities"));
        if (!System) return Now < 2 ? false : Fail(TEXT("Missing the initialized ability system."));
        UFunction* Query = System->FindFunction(TEXT("GetGameplayTagCount"));
        auto* Argument = Query ? FindFProperty<FStructProperty>(Query, TEXT("GameplayTag")) : nullptr;
        auto* Total = Query ? CastField<FIntProperty>(Query->GetReturnProperty()) : nullptr;
        if (!Result || !Count || !Argument || Argument->Struct != FGameplayTag::StaticStruct() || !Total)
            return Fail(TEXT("Incompatible ability system signature."));
        auto TagCount = [&](FName Key = TEXT("PowerShift.Scan.Active"))
        {
            FStructOnScope Packet(Query);
            *Argument->ContainerPtrToValuePtr<FGameplayTag>(Packet.GetStructMemory()) =
                FGameplayTag::RequestGameplayTag(Key);
            System->ProcessEvent(Query, Packet.GetStructMemory());
            return Total->GetPropertyValue_InContainer(Packet.GetStructMemory());
        };
        auto TryScan = [&]()
        {
            FStructOnScope Packet(Activate);
            Pawn->ProcessEvent(Activate, Packet.GetStructMemory());
            return Result->GetPropertyValue_InContainer(Packet.GetStructMemory());
        };
        auto* Power = Pawn->FindFunction(TEXT("GetScanPower"));
        auto* Reading = Power ? CastField<FIntProperty>(Power->GetReturnProperty()) : nullptr;
        auto* Echoes = FindFProperty<FIntProperty>(Type, TEXT("CompletedEchoes"));
        if (!Reading || !Echoes) return Fail(TEXT("Missing the GAS attribute or ability task counters."));
        const auto ScanPower = [&]()
        {
            FStructOnScope Packet(Power);
            Pawn->ProcessEvent(Power, Packet.GetStructMemory());
            return Reading->GetPropertyValue_InContainer(Packet.GetStructMemory());
        };
        const FName Cue(TEXT("GameplayCue.PowerShift.Scan"));
        const int32 Pulses = Count->GetPropertyValue_InContainer(Pawn);
        if (!Pulses) return false;
        if (Pulses != 1) return Fail(TEXT("Unexpected repeated scan before reactivation."));
        if (First < 0)
        {
            if (ScanPower() != 19 || TagCount(Cue) != 1 || Echoes->GetPropertyValue_InContainer(Pawn) != 0)
                return Fail(TEXT("Expected the additive attribute, active GameplayCue and pending task."));
            if (TagCount() != 1 || TryScan() || Count->GetPropertyValue_InContainer(Pawn) != 1)
                return Fail(TEXT("Expected a single timed tag and blocked repeat cast."));
            First = Now;
            return false;
        }
        if (TagCount() == 1)
        {
            if (TagCount(Cue) == 0 && Echoes->GetPropertyValue_InContainer(Pawn) == 1 && ScanPower() == 19)
                bEchoed = Now - First >= .10f;
            return false;
        }
        auto* Recovered = FindFProperty<FIntProperty>(Type, TEXT("RecoveredScans"));
        if (!Recovered || Recovered->GetPropertyValue_InContainer(Pawn) != 1)
            return Fail(TEXT("Expected exactly one async tag removal from the generated GAS node."));
        if (!bEchoed || ScanPower() != 12 || TagCount(Cue) != 0)
            return Fail(TEXT("Delayed GAS task, cue removal or attribute restoration failed."));
        if (Now - First < .95f || Now - First > 1.65f || !TryScan() ||
            Count->GetPropertyValue_InContainer(Pawn) != 2 || TagCount() != 1 || ScanPower() != 19 || TagCount(Cue) != 1)
            return Fail(TEXT("GameplayEffect expiration or the second activation failed."));
        FEndPlayMapCommand().Update();
        bStopping = true;
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftAbilityTest, "UnrealNet.Editor.ShiftAbility",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftAbilityTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftAbility="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftAbility.ps1 in a prepared PowerShift copy."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    if (Mode != TEXT("Native") || GEditor->IsPlaySessionInProgress() || !Project.Contains(TEXT("/out/")) ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftSentinel.cs"))) return false;
    const FString File = FPackageName::LongPackageNameToFilename(TEXT("/Game/PowerShift/Calibration"),
        FPackageName::GetMapPackageExtension());
    if (!UEditorLoadingAndSavingUtils::LoadMap(File)) return false;
    FStartPIECommand(false).Update();
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftAbility::FCheck(*this));
    return true;
}
#endif
