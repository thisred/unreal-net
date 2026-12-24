#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetReflection.h"

#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameplayTagContainer.h"
#include "Internationalization/Text.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftNames
{
UClass* Resolve(bool bNative)
{
    return bNative ? FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftNamesProbe"))
                   : FUnrealNetReflection::Find(TEXT("PowerShiftManaged.AShiftNamesProbe"));
}

template <typename T, typename PropertyType>
T* Field(UStruct* Owner, void* Data, FName Name)
{
    const auto* Property = FindFProperty<PropertyType>(Owner, Name);
    return Property ? Property->template ContainerPtrToValuePtr<T>(Data) : nullptr;
}

FGameplayTag* TagField(UStruct* Owner, void* Data, FName Name)
{
    const auto* Property = FindFProperty<FStructProperty>(Owner, Name);
    return Property && Property->Struct == FGameplayTag::StaticStruct()
               ? Property->ContainerPtrToValuePtr<FGameplayTag>(Data)
               : nullptr;
}

bool Verify(AActor& Actor, FGameplayTag Registered)
{
    UClass* Type = Actor.GetClass();
    auto* Function = Type->FindFunctionByName(TEXT("VerifyNames"));
    if (!Function)
        return false;
    FStructOnScope Args(Function);
    void* Data = Args.GetStructMemory();
    auto* Incoming = Field<FName, FNameProperty>(Function, Data, TEXT("Incoming"));
    auto* Localized = Field<FText, FTextProperty>(Function, Data, TEXT("Localized"));
    auto* Status = TagField(Function, Data, TEXT("Status"));
    const auto* Alias = Field<FName, FNameProperty>(Function, Data, TEXT("Alias"));
    const auto* Picked = TagField(Function, Data, TEXT("Picked"));
    const auto* Result = Field<FText, FTextProperty>(Function, Data, TEXT("ReturnValue"));
    const auto* ProbeName = Field<FName, FNameProperty>(Type, &Actor, TEXT("ProbeName"));
    const auto* ProbeText = Field<FText, FTextProperty>(Type, &Actor, TEXT("ProbeText"));
    const auto* ProbeTag = TagField(Type, &Actor, TEXT("ProbeTag"));
    if (!Incoming || !Localized || !Status || !Alias || !Picked || !Result || !ProbeName || !ProbeText || !ProbeTag ||
        !ProbeName->IsNone() || !ProbeText->IsEmpty() || ProbeTag->IsValid() || !Alias->IsNone())
        return false;

    const FText Expected = NSLOCTEXT("Orbit.ShiftNames", "GateLabel", "Shift Gate");
    *Incoming = FName(TEXT("ShiftPilot_3"));
    *Localized = Expected;
    *Status = Registered;
    Actor.ProcessEvent(Function, Data);
    const auto SameText = [&Expected](const FText& Value)
    {
        return Value.ToString() == Expected.ToString() &&
               FTextInspector::GetNamespace(Value) == FTextInspector::GetNamespace(Expected) &&
               FTextInspector::GetKey(Value) == FTextInspector::GetKey(Expected);
    };
    return FTextInspector::GetKey(Expected).IsSet() && FTextInspector::GetNamespace(Expected).IsSet() &&
           *ProbeName == TEXT("ShiftPilot_3") && *Alias == TEXT("ShiftPilot_4") &&
           *ProbeTag == Registered && *Picked == Registered && SameText(*ProbeText) && SameText(*Result);
}

class FCheck final : public IAutomationLatentCommand
{
    enum class EStage { Compile, Play, Stop };
    EStage Stage = EStage::Compile;
    FAutomationTestBase& Test;
    bool bNative;
    double Deadline = FPlatformTime::Seconds() + 120.0;

    bool Fail(const FString& Reason)
    {
        Test.AddError(Reason);
        if (GEditor->IsPlaySessionInProgress())
            FEndPlayMapCommand().Update();
        return true;
    }

  public:
    FCheck(FAutomationTestBase& InTest, bool bInNative) : Test(InTest), bNative(bInNative) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(FString::Printf(TEXT("Timed out in ShiftNames stage %d."), int32(Stage)));
        if (FUnrealNetActions::IsBusy())
            return false;
        if (Stage == EStage::Stop)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            Test.AddInfo(bNative ? TEXT("Verified ShiftNames Native.") : TEXT("Verified ShiftNames Dynamic."));
            return true;
        }
        UClass* Type = Resolve(bNative);
        if (!IsValid(Type) || Type->HasAnyClassFlags(CLASS_Native) != bNative || !Type->IsChildOf<AActor>())
            return Fail(TEXT("Expected the selected native or dynamic ShiftNames actor."));
        if (Stage == EStage::Compile)
        {
            if (!bNative && !FUnrealNetActions::Succeeded())
                return Fail(TEXT("Failed to compile the dynamic names actor."));
            UWorld* World = GEditor->GetEditorWorldContext().World();
            FActorSpawnParameters Params;
            Params.ObjectFlags = RF_Transient | RF_NonPIEDuplicateTransient | RF_Transactional;
            Params.bCreateActorPackage = false;
            if (!World || !World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params))
                return Fail(TEXT("Could not place the ShiftNames actor."));
            FStartPIECommand(false).Update();
            Stage = EStage::Play;
            return false;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return false;
        UClass* LabType = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.PowerLab"));
        if (!LabType)
            return Fail(TEXT("Missing APowerLab."));
        TActorIterator<AActor> Lab(World, LabType);
        if (!Lab || Lab->GetClass()->GetPathName() != TEXT("/Game/PowerShift/Blueprints/BP_Calibration.BP_Calibration_C"))
            return Fail(TEXT("Missing the original BP_Calibration actor in PIE."));
        TActorIterator<AActor> It(World, Type);
        const auto* Marker = FindFProperty<FIntProperty>(Type, TEXT("NamesStage"));
        if (!It || !Marker)
            return Fail(TEXT("Missing ShiftNames actor or marker in PIE."));
        if (Marker->GetPropertyValue_InContainer(*It) == 0)
            return false;
        const FGameplayTag Registered = FGameplayTag::RequestGameplayTag(FName(TEXT("Orbit.Shift.Probe")), false);
        if (!Registered.IsValid())
            return Fail(TEXT("Config/Tags/ShiftNames.ini did not register Orbit.Shift.Probe."));
        if (!Verify(**It, Registered) || Marker->GetPropertyValue_InContainer(*It) != 6)
            return Fail(FString::Printf(TEXT("FName, FText or FGameplayTag property or function check failed at managed stage %d."),
                                        Marker->GetPropertyValue_InContainer(*It)));
        FEndPlayMapCommand().Update();
        Stage = EStage::Stop;
        return false;
    }
};
} // namespace UnrealNetShiftNames

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftNamesTest, "UnrealNet.Editor.ShiftNames",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftNamesTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftNames="), Mode))
    {
        AddInfo(TEXT("Skipped. Run Test-ShiftNames.ps1 with a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    const bool bNative = Mode == TEXT("Native");
    if ((!bNative && Mode != TEXT("Dynamic")) || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftNamesProbe.cs")) ||
        !FPaths::FileExists(Project / TEXT("Config/Tags/ShiftNames.ini")))
    {
        AddError(TEXT("Start Test-ShiftNames.ps1 in a clean temporary PowerShiftManaged project."));
        return false;
    }
    constexpr TCHAR MapPath[] = TEXT("/Game/PowerShift/Calibration");
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!World || World->GetOutermost()->GetName() != MapPath)
    {
        const FString File = FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
        World = UEditorLoadingAndSavingUtils::LoadMap(File);
    }
    if (!World || World->GetOutermost()->GetName() != MapPath ||
        (!bNative && !FUnrealNetActions::Start(TEXT("compile"))))
    {
        AddError(TEXT("Cannot load Calibration or start the ShiftNames compile."));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftNames::FCheck(*this, bNative));
    return true;
}

#endif
