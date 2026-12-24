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
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftMath
{
UClass* Resolve(bool bNative)
{
    return bNative ? FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftMathProbe"))
                   : FUnrealNetReflection::Find(TEXT("PowerShiftManaged.AShiftMathProbe"));
}

template <typename T>
T* Field(UStruct* Type, void* Data, FName Name)
{
    auto* Property = FindFProperty<FStructProperty>(Type, Name);
    return Property && Property->Struct == TBaseStructure<T>::Get() ? Property->ContainerPtrToValuePtr<T>(Data)
                                                                    : nullptr;
}

bool Verify(AActor& Actor)
{
    UClass* Type = Actor.GetClass();
    auto* Function = Type->FindFunctionByName(TEXT("VerifyMath"));
    if (!Function)
        return false;
    FStructOnScope Args(Function);
    void* Data = Args.GetStructMemory();
    auto* Angles = Field<FRotator>(Function, Data, TEXT("Angles"));
    auto* Incoming = Field<FTransform>(Function, Data, TEXT("Incoming"));
    auto* Color = Field<FLinearColor>(Function, Data, TEXT("Color"));
    auto* Adjusted = Field<FLinearColor>(Function, Data, TEXT("Adjusted"));
    const auto* Result = Field<FTransform>(Function, Data, TEXT("ReturnValue"));
    const auto* Aim = Field<FRotator>(Type, &Actor, TEXT("ProbeAim"));
    const auto* Pose = Field<FTransform>(Type, &Actor, TEXT("ProbePose"));
    const auto* Tint = Field<FLinearColor>(Type, &Actor, TEXT("ProbeTint"));
    if (!Angles || !Incoming || !Color || !Adjusted || !Result || !Aim || !Pose || !Tint ||
        !Aim->Equals(FRotator::ZeroRotator) || !Pose->Equals(FTransform::Identity) ||
        !Tint->Equals(FLinearColor::Transparent))
        return false;
    *Angles = FRotator(10, -20, 30);
    *Incoming = FTransform(FQuat(.5, -.5, .5, .5), FVector(1, 2, 3), FVector(2, 3, 4));
    *Color = FLinearColor(.125f, .25f, 2.f, .5f);
    Actor.ProcessEvent(Function, Data);
    FTransform Expected = *Incoming;
    Expected.SetTranslation(FVector(11, -18, 33));
    return Aim->Equals(*Angles) && Pose->Equals(*Incoming) && Tint->Equals(*Color) &&
           Result->Equals(Expected) && Adjusted->Equals(FLinearColor(.25f, 2.f, .125f, .5f));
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
            return Fail(FString::Printf(TEXT("Timed out in ShiftMath stage %d."), int32(Stage)));
        if (FUnrealNetActions::IsBusy())
            return false;
        if (Stage == EStage::Stop)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            Test.AddInfo(bNative ? TEXT("Verified ShiftMath Native.") : TEXT("Verified ShiftMath Dynamic."));
            return true;
        }
        UClass* Type = Resolve(bNative);
        if (!IsValid(Type) || Type->HasAnyClassFlags(CLASS_Native) != bNative || !Type->IsChildOf<AActor>())
            return Fail(TEXT("Expected the selected native or dynamic ShiftMath actor."));
        if (Stage == EStage::Compile)
        {
            if (!bNative && !FUnrealNetActions::Succeeded())
                return Fail(TEXT("Failed to compile the dynamic math actor."));
            UWorld* World = GEditor->GetEditorWorldContext().World();
            FActorSpawnParameters Params;
            Params.ObjectFlags = RF_Transient | RF_NonPIEDuplicateTransient | RF_Transactional;
            Params.bCreateActorPackage = false;
            if (!World || !World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params))
                return Fail(TEXT("Could not place the ShiftMath actor."));
            FStartPIECommand(false).Update();
            Stage = EStage::Play;
            return false;
        }
        UWorld* World = GEditor->PlayWorld;
        if (!World || !World->HasBegunPlay())
            return false;
        TActorIterator<AActor> It(World, Type);
        const auto* Marker = FindFProperty<FIntProperty>(Type, TEXT("MathStage"));
        if (!It || !Marker)
            return Fail(TEXT("Missing ShiftMath actor or marker in PIE."));
        if (Marker->GetPropertyValue_InContainer(*It) == 0)
            return false;
        if (!Verify(**It) || Marker->GetPropertyValue_InContainer(*It) != 4)
            return Fail(FString::Printf(TEXT("Math property or function check failed at managed stage %d."),
                                        Marker->GetPropertyValue_InContainer(*It)));
        FEndPlayMapCommand().Update();
        Stage = EStage::Stop;
        return false;
    }
};
} // namespace UnrealNetShiftMath

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftMathTest, "UnrealNet.Editor.ShiftMath",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftMathTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftMath="), Mode))
    {
        AddInfo(TEXT("Skipped. Run Test-ShiftMath.ps1 with a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    const bool bNative = Mode == TEXT("Native");
    if ((!bNative && Mode != TEXT("Dynamic")) || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftMathProbe.cs")) ||
        !FAutomationEditorCommonUtils::CreateNewMap() || (!bNative && !FUnrealNetActions::Start(TEXT("compile"))))
    {
        AddError(TEXT("Start Test-ShiftMath.ps1 in a clean temporary PowerShiftManaged project."));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftMath::FCheck(*this, bNative));
    return true;
}

#endif
