#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/TextRenderComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "OrbitScriptComponent.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace UnrealNetPowerLab
{
constexpr TCHAR MapPath[] = TEXT("/Game/PowerShift/Calibration");

bool CheckChoice(AActor* Lab, FName Name, const TCHAR* Blueprint, const TCHAR* Parent)
{
    const auto* Field = FindFProperty<FClassProperty>(Lab->GetClass(), Name);
    const auto* Choice = Field ? Cast<UClass>(Field->GetObjectPropertyValue_InContainer(Lab)) : nullptr;
    return Choice && Field->MetaClass == AActor::StaticClass() && Choice->GetPathName() == Blueprint &&
           Choice->GetSuperClass() && Choice->GetSuperClass()->GetPathName() == Parent;
}

AActor* FindLab()
{
    auto* World = GEditor->GetEditorWorldContext().World();
    auto* Native = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.PowerLab"));
    if (!World || World->GetOutermost()->GetName() != MapPath || !Native || !Native->HasAnyClassFlags(CLASS_Native))
        return nullptr;
    AActor* Lab = nullptr;
    for (TActorIterator<AActor> It(World, Native); It; ++It)
    {
        if (Lab)
            return nullptr;
        Lab = *It;
    }
    if (!Lab || Lab->GetClass()->GetPathName() != TEXT("/Game/PowerShift/Blueprints/BP_Calibration.BP_Calibration_C") ||
        Lab->GetClass()->GetSuperClass() != Native || !Lab->ActorHasTag(TEXT("PowerShift.Lab")) ||
        !Lab->GetRootComponent() || Lab->GetRootComponent()->GetFName() != TEXT("Facility") ||
        !CheckChoice(Lab, TEXT("RulesClass"), TEXT("/Game/PowerShift/Blueprints/BP_Rules.BP_Rules_C"),
                     TEXT("/Script/OrbitBridge.PowerRules")) ||
        !CheckChoice(Lab, TEXT("GateClass"), TEXT("/Game/PowerShift/Blueprints/BP_Lift.BP_Lift_C"),
                     TEXT("/Script/OrbitBridge.PowerGate")))
        return nullptr;
    const auto* Bridge = Lab->FindComponentByClass<UOrbitScriptComponent>();
    const auto* Reach = FindFProperty<FFloatProperty>(Native, TEXT("Reach"));
    const auto* Scale = FindFProperty<FFloatProperty>(Native, TEXT("LightScale"));
    if (!Bridge || Bridge->PrimaryComponentTick.TickGroup != TG_PrePhysics ||
        !Reach || Reach->GetPropertyValue_InContainer(Lab) != 280.f ||
        !Scale || Scale->GetPropertyValue_InContainer(Lab) != 1.f)
        return nullptr;
    return Lab;
}

bool CheckPreview(FAutomationTestBase& Test, AActor* Lab, bool bChanged)
{
    // Check the real preview in place. Running the construction script here would mask a missing refresh.
    int32 Total = 0, Batches = 0, Instances = 0, Labels = 0, Lights = 0, Extra = 0;
    bool bKeyLight = false;
    TInlineComponentArray<USceneComponent*> Parts(Lab);
    for (const auto* Part : Parts)
    {
        if (!Part->ComponentHasTag(TEXT("UnrealNet.EditorPreview")))
            continue;
        if (!Part->HasAnyFlags(RF_Transient) || !Part->IsRegistered() || !Part->ComponentHasTag(TEXT("FacilityPart")))
            return false;
        ++Total;
        if (const auto* Batch = Cast<UInstancedStaticMeshComponent>(Part))
        {
            ++Batches;
            Instances += Batch->GetInstanceCount();
        }
        else if (Part->IsA<UTextRenderComponent>())
            ++Labels;
        else if (const auto* Light = Cast<UPointLightComponent>(Part))
        {
            ++Lights;
            if (Light->GetRelativeLocation().X == 3200 && FMath::IsNearlyEqual(Light->Intensity, 3.45f))
                bKeyLight = true;
            if (Part->ComponentHasTag(TEXT("PowerLab.FactoryProbe")) && Light->Intensity == 17.f)
                ++Extra;
        }
    }
    Test.AddInfo(FString::Printf(TEXT("Facility: %d parts, %d batches, %d instances, %d labels, %d lights, %d probes."),
                                 Total, Batches, Instances, Labels, Lights, Extra));
    const int32 Delta = bChanged ? 1 : 0;
    return Total == 300 + Delta && Batches == 29 && Instances == 1690 && Labels == 9 && bKeyLight &&
           Lights == 17 + Delta && Extra == Delta;
}

class FCheckGameplay final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    double Deadline = FPlatformTime::Seconds() + 90;
    bool bStarted = false;
    bool bStopping = false;

    bool Run(UWorld* World, const TCHAR* Script)
    {
        const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / Script);
        return FPaths::FileExists(File) && GEditor->Exec(World, *FString::Printf(TEXT("py \"%s\""), *File));
    }

  public:
    explicit FCheckGameplay(FAutomationTestBase& InTest) : Test(InTest) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() > Deadline)
        {
            Test.AddError(TEXT("Timed out validating the PowerShift PIE world."));
            if (GEditor->PlayWorld)
                FEndPlayMapCommand().Update();
            return true;
        }
        if (!bStarted)
        {
            if (!FindLab() || !Run(GEditor->GetEditorWorldContext().World(), TEXT("Tests/CheckFacility.py")))
            {
                Test.AddError(TEXT("Cannot run the original Calibration editor validation."));
                return true;
            }
            FStartPIECommand(false).Update();
            bStarted = true;
            return false;
        }
        UWorld* Play = GEditor->PlayWorld;
        if (bStopping)
        {
            if (Play)
                return false;
            Test.AddInfo(TEXT("Verified PowerLab Gameplay."));
            return true;
        }
        if (!Play || !Play->HasBegunPlay() || Play->GetTimeSeconds() < .1f)
            return false;
        if (!Run(Play, TEXT("Tests/CheckFacility.py")) || !Run(Play, TEXT("../PowerShiftShared/TestRules.py")))
            Test.AddError(TEXT("Cannot run the original PowerShift PIE checks."));
        FEndPlayMapCommand().Update();
        bStopping = true;
        return false;
    }
};

class FCheckLab final : public IAutomationLatentCommand
{
    enum class EStage { Initial, Changed, Restored, Reopen };
    FAutomationTestBase& Test;
    FString Source;
    TArray<uint8> Original;
    FString Changed;
    TWeakObjectPtr<AActor> OriginalLab;
    EStage Stage;
    double Deadline = FPlatformTime::Seconds() + 120.0;

    bool Fail(const FString& Error)
    {
        Test.AddError(FString::Printf(TEXT("PowerLab stage %d: %s"), int32(Stage), *Error));
        return true;
    }

    bool Compile(EStage Next)
    {
        Stage = Next;
        Deadline = FPlatformTime::Seconds() + 120.0;
        return FUnrealNetActions::Start(TEXT("compile")) ? false : Fail(TEXT("Cannot start C# compilation."));
    }

  public:
    FCheckLab(FAutomationTestBase& InTest, FString InSource, bool bReopen)
        : Test(InTest), Source(MoveTemp(InSource)), Stage(bReopen ? EStage::Reopen : EStage::Initial)
    {
    }

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out waiting for the C# editor."));
        if (FUnrealNetActions::IsBusy())
            return false;
        AActor* Lab = FindLab();
        if (!Lab)
            return Fail(TEXT("Missing Calibration actor, Blueprint parent, class selections or native defaults."));
        if (Stage == EStage::Initial || Stage == EStage::Reopen)
        {
            if (!CheckPreview(Test, Lab, false))
                return Fail(TEXT("Unexpected initial Facility preview."));
            if (Stage == EStage::Reopen)
            {
                Test.AddInfo(TEXT("Verified PowerLab LabReopen."));
                return true;
            }
            OriginalLab = Lab;
            // Change only the method body. The schema and the user-authored level and Blueprints stay intact.
            const TCHAR* Before = TEXT("private static ScenePreview Preview() => FacilityLayout.CreatePreview();");
            const TCHAR* After = TEXT("private static ScenePreview Preview() { var p = FacilityLayout.CreatePreview(); ")
                                 TEXT("p.AddPointLight(FTransform.Identity, new FLinearColor(1, 1, 1), 17, 400, 5, ")
                                 TEXT("tag: \"PowerLab.FactoryProbe\"); return p; }");
            if (!FFileHelper::LoadFileToArray(Original, *Source) || !FFileHelper::LoadFileToString(Changed, *Source) ||
                Changed.ReplaceInline(Before, After, ESearchCase::CaseSensitive) != 1 ||
                !FFileHelper::SaveStringToFile(Changed, *Source, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
                return Fail(TEXT("Cannot edit the isolated APowerLab preview factory."));
            return Compile(EStage::Changed);
        }
        if (!FUnrealNetActions::Succeeded() || OriginalLab.Get() != Lab)
            return Fail(TEXT("Recompilation failed or replaced the original native Blueprint instance."));
        if (!CheckPreview(Test, Lab, Stage == EStage::Changed))
            return Fail(TEXT("The live Facility preview did not match its compiled factory."));
        if (Stage == EStage::Changed)
        {
            FString Current;
            if (!FFileHelper::LoadFileToString(Current, *Source) || !Current.Equals(Changed, ESearchCase::CaseSensitive) ||
                !FFileHelper::SaveArrayToFile(Original, *Source))
                return Fail(TEXT("Cannot safely restore the original isolated factory."));
            return Compile(EStage::Restored);
        }
        Test.AddInfo(TEXT("Verified PowerLab Lab."));
        return true;
    }
};
} // namespace UnrealNetPowerLab

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetPowerLabTest, "UnrealNet.Editor.PowerLab",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetPowerLabTest::RunTest(const FString&)
{
    using namespace UnrealNetPowerLab;
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetPowerLab="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-PowerLab.ps1 on a prepared temporary PowerShiftManaged copy."));
        return true;
    }
    const bool bReopen = Mode == TEXT("LabReopen");
    const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    const FString Source = Folder / TEXT("Managed/APowerLab.cs");
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if ((!bReopen && Mode != TEXT("Lab") && Mode != TEXT("Gameplay")) || !Folder.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Source))
    {
        AddError(TEXT("Expected an idle, clean PowerShiftManaged copy under out/."));
        return false;
    }
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!World || World->GetOutermost()->GetName() != MapPath)
    {
        const FString File = FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
        if (!UEditorLoadingAndSavingUtils::LoadMap(File))
        {
            AddError(TEXT("Cannot load the original PowerShift Calibration map."));
            return false;
        }
    }
    if (Mode == TEXT("Gameplay"))
        AddCommand(new FCheckGameplay(*this));
    else
        AddCommand(new FCheckLab(*this, Source, bReopen));
    return true;
}

#endif
