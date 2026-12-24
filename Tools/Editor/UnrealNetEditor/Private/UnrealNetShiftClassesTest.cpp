#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetReflection.h"

#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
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

namespace UnrealNetShiftClasses
{
UClass* Resolve(bool bNative)
{
    return bNative ? FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftClassesProbe"))
                   : FUnrealNetReflection::Find(TEXT("PowerShiftManaged.AShiftClassesProbe"));
}

FClassProperty* ClassField(UStruct* Owner, FName Name, UClass* Base)
{
    auto* Field = FindFProperty<FClassProperty>(Owner, Name);
    return Field && Field->MetaClass == Base ? Field : nullptr;
}

UClass* Selection(AActor& Lab, FName Name)
{
    const auto* Field = FindFProperty<FClassProperty>(Lab.GetClass(), Name);
    return Field ? Cast<UClass>(Field->GetObjectPropertyValue_InContainer(&Lab)) : nullptr;
}

bool Verify(AActor& Actor, AActor& Lab, bool bNative)
{
    UClass* Type = Actor.GetClass();
    UClass* Any = AActor::StaticClass();
    UClass* Gate = FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.PowerGate"));
    UClass* Lift = Selection(Lab, TEXT("GateClass"));
    UClass* Rules = Selection(Lab, TEXT("RulesClass"));
    if (!Gate || !Lift || !Rules || Lift->GetSuperClass() != Gate ||
        Lift->GetPathName() != TEXT("/Game/PowerShift/Blueprints/BP_Lift.BP_Lift_C") ||
        Rules->GetPathName() != TEXT("/Game/PowerShift/Blueprints/BP_Rules.BP_Rules_C"))
        return false;
    UClass* Target = bNative ? Gate : Type;
    UClass* Selected = bNative ? Lift : Type;
    auto* Function = Type->FindFunctionByName(TEXT("VerifyClasses"));
    auto* Event = Type->FindFunctionByName(TEXT("EchoClass"));
    const auto* Wide = ClassField(Type, TEXT("WideChoice"), Any);
    const auto* Restricted = ClassField(Type, TEXT("RestrictedChoice"), Target);
    const auto* Marker = FindFProperty<FIntProperty>(Type, TEXT("ClassesStage"));
    if (!Function || !Event || !Wide || !Restricted || !Marker || Rules->IsChildOf(Target) ||
        !ClassField(Event, TEXT("Choice"), Target) || !ClassField(Event, TEXT("Mirror"), Any) ||
        !ClassField(Event, TEXT("Delivered"), Target) || !ClassField(Event, TEXT("ReturnValue"), Target) ||
        Wide->GetObjectPropertyValue_InContainer(&Actor) || Restricted->GetObjectPropertyValue_InContainer(&Actor) ||
        Wide->GetObjectPropertyValue_InContainer(Type->GetDefaultObject()) ||
        Restricted->GetObjectPropertyValue_InContainer(Type->GetDefaultObject()))
        return false;

    const auto* Candidate = ClassField(Function, TEXT("Candidate"), Target);
    const auto* Broad = ClassField(Function, TEXT("Broad"), Any);
    const auto* Previous = ClassField(Function, TEXT("Previous"), Any);
    const auto* Echoed = ClassField(Function, TEXT("Echoed"), Target);
    const auto* Result = ClassField(Function, TEXT("ReturnValue"), Target);
    if (!Candidate || !Broad || !Previous || !Echoed || !Result)
        return false;

    const auto Invoke = [&](UClass* Input, UClass* Blueprint, UClass* Before)
    {
        FStructOnScope Args(Function);
        void* Data = Args.GetStructMemory();
        Candidate->SetObjectPropertyValue_InContainer(Data, Input);
        Broad->SetObjectPropertyValue_InContainer(Data, Blueprint);
        Previous->SetObjectPropertyValue_InContainer(Data, Before);
        Actor.ProcessEvent(Function, Data);
        return Marker->GetPropertyValue_InContainer(&Actor) == 6 &&
               Wide->GetObjectPropertyValue_InContainer(&Actor) == Blueprint &&
               Restricted->GetObjectPropertyValue_InContainer(&Actor) == Input &&
               Previous->GetObjectPropertyValue_InContainer(Data) == Blueprint &&
               Echoed->GetObjectPropertyValue_InContainer(Data) == Input &&
               Result->GetObjectPropertyValue_InContainer(Data) == Input;
    };
    // A null result alone would also pass if dispatch failed, so require a successful event and ref value each time.
    return Invoke(Selected, Lift, nullptr) && Invoke(nullptr, nullptr, Lift) && Invoke(Target, Lift, nullptr);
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
            return Fail(FString::Printf(TEXT("Timed out in ShiftClasses stage %d."), int32(Stage)));
        if (FUnrealNetActions::IsBusy())
            return false;
        if (Stage == EStage::Stop)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            Test.AddInfo(bNative ? TEXT("Verified ShiftClasses Native.") : TEXT("Verified ShiftClasses Dynamic."));
            return true;
        }
        UClass* Type = Resolve(bNative);
        if (!IsValid(Type) || Type->HasAnyClassFlags(CLASS_Native) != bNative || !Type->IsChildOf<AActor>())
            return Fail(TEXT("Expected the selected native or dynamic ShiftClasses actor."));
        if (Stage == EStage::Compile)
        {
            if (!bNative && !FUnrealNetActions::Succeeded())
                return Fail(TEXT("Failed to compile the dynamic class selection actor."));
            UWorld* World = GEditor->GetEditorWorldContext().World();
            FActorSpawnParameters Params;
            Params.ObjectFlags = RF_Transient | RF_NonPIEDuplicateTransient | RF_Transactional;
            Params.bCreateActorPackage = false;
            if (!World || !World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params))
                return Fail(TEXT("Could not place the ShiftClasses actor."));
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
        const auto* Marker = FindFProperty<FIntProperty>(Type, TEXT("ClassesStage"));
        if (!It || !Marker)
            return Fail(TEXT("Missing ShiftClasses actor or marker in PIE."));
        if (Marker->GetPropertyValue_InContainer(*It) == 0)
            return false;
        if (!Verify(**It, **Lab, bNative))
            return Fail(FString::Printf(TEXT("TSubclassOf property or function check failed at managed stage %d."),
                                        Marker->GetPropertyValue_InContainer(*It)));
        FEndPlayMapCommand().Update();
        Stage = EStage::Stop;
        return false;
    }
};
} // namespace UnrealNetShiftClasses

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftClassesTest, "UnrealNet.Editor.ShiftClasses",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftClassesTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftClasses="), Mode))
    {
        AddInfo(TEXT("Skipped. Run Test-ShiftClasses.ps1 with a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    const bool bNative = Mode == TEXT("Native");
    if ((!bNative && Mode != TEXT("Dynamic")) || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftClassesProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftClasses.ps1 in a clean temporary PowerShiftManaged project."));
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
        AddError(TEXT("Cannot load Calibration or start the ShiftClasses compile."));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftClasses::FCheck(*this, bNative));
    return true;
}

#endif
