#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetReflection.h"

#include "Editor.h"
#include "Engine/StaticMesh.h"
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
#include "UObject/SoftObjectPtr.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftSoft
{
UClass* Resolve(bool bNative)
{
    return bNative ? FindObject<UClass>(nullptr, TEXT("/Script/OrbitBridge.ShiftSoftProbe"))
                   : FUnrealNetReflection::Find(TEXT("PowerShiftManaged.AShiftSoftProbe"));
}

const FSoftObjectProperty* ObjectField(UStruct* Owner, FName Name, UClass* Base = UObject::StaticClass())
{
    const auto* Field = FindFProperty<FSoftObjectProperty>(Owner, Name);
    return Field && !CastField<FSoftClassProperty>(Field) && Field->PropertyClass == Base ? Field : nullptr;
}

const FSoftClassProperty* ClassField(UStruct* Owner, FName Name, UClass* Base = AActor::StaticClass())
{
    const auto* Field = FindFProperty<FSoftClassProperty>(Owner, Name);
    return Field && Field->MetaClass == Base ? Field : nullptr;
}

bool Verify(AActor& Actor, AActor& Lab)
{
    UClass* Type = Actor.GetClass();
    auto* Function = Type->FindFunctionByName(TEXT("VerifySoft"));
    auto* Event = Type->FindFunctionByName(TEXT("EchoSoft"));
    const auto* Asset = ObjectField(Type, TEXT("ProbeAsset"));
    const auto* Choice = ClassField(Type, TEXT("ProbeActor"));
    const auto* Mesh = ObjectField(Type, TEXT("ProbeMesh"), UStaticMesh::StaticClass());
    const auto* Subclass = ClassField(Type, TEXT("ProbeSubclass"), Type);
    const auto* Marker = FindFProperty<FIntProperty>(Type, TEXT("SoftStage"));
    if (!Function || !Event || !Asset || !Choice || !Mesh || !Subclass || !Marker ||
        !ObjectField(Event, TEXT("SourceAsset")) || !ClassField(Event, TEXT("SourceType")) ||
        !ObjectField(Event, TEXT("Mirror")) || !ClassField(Event, TEXT("Delivered")) ||
        !ObjectField(Event, TEXT("ReturnValue")))
        return false;
    const FSoftObjectProperty* Properties[] = {Asset, Choice, Mesh, Subclass};
    for (const auto* Field : Properties)
        if (!Field->GetPropertyValue_InContainer(&Actor).IsNull() ||
            !Field->GetPropertyValue_InContainer(Type->GetDefaultObject()).IsNull())
            return false;

    const auto* InputAsset = ObjectField(Function, TEXT("Asset"));
    const auto* InputClass = ClassField(Function, TEXT("ActorType"));
    const auto* Previous = ObjectField(Function, TEXT("Previous"));
    const auto* Echoed = ClassField(Function, TEXT("Echoed"));
    const auto* Result = ClassField(Function, TEXT("ReturnValue"));
    if (!InputAsset || !InputClass || !Previous || !Echoed || !Result)
        return false;

    const FSoftObjectPath LiftAsset(TEXT("/Game/PowerShift/Blueprints/BP_Lift.BP_Lift"));
    const FSoftObjectPath LiftClass(TEXT("/Game/PowerShift/Blueprints/BP_Lift.BP_Lift_C"));
    const auto* Gate = FindFProperty<FClassProperty>(Lab.GetClass(), TEXT("GateClass"));
    if (!Gate || !LiftAsset.ResolveObject() || !LiftClass.ResolveObject() ||
        Gate->GetObjectPropertyValue_InContainer(&Lab) != LiftClass.ResolveObject())
        return false;

    // Choose an installed but unloaded asset. A loader that resolves it eagerly would pass a path-only check.
    FSoftObjectPath Unloaded;
    for (const TCHAR* Path : {TEXT("/Engine/EngineMeshes/SM_Projectile.SM_Projectile"),
                              TEXT("/Engine/EditorMeshes/PhAT_FloorBox.PhAT_FloorBox"),
                              TEXT("/Engine/EditorMeshes/MatineeCam_SM.MatineeCam_SM")})
    {
        FSoftObjectPath Candidate(Path);
        if (FPackageName::DoesPackageExist(Candidate.GetLongPackageName()) && !Candidate.ResolveObject())
        {
            Unloaded = Candidate;
            break;
        }
    }
    if (Unloaded.IsNull())
        return false;
    const FSoftObjectPath Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    const FSoftObjectPath Optional(TEXT("/Game/PowerShift/Optional/BP_SoftProbe.BP_SoftProbe_C"));
    const FSoftObjectPath Empty;
    const auto Invoke = [&](const FSoftObjectPath& ObjectPath, const FSoftObjectPath& ClassPath,
                            const FSoftObjectPath& Before)
    {
        FStructOnScope Args(Function);
        void* Data = Args.GetStructMemory();
        InputAsset->SetPropertyValue_InContainer(Data, FSoftObjectPtr(ObjectPath));
        InputClass->SetPropertyValue_InContainer(Data, FSoftObjectPtr(ClassPath));
        Previous->SetPropertyValue_InContainer(Data, FSoftObjectPtr(Before));
        Actor.ProcessEvent(Function, Data);
        return Marker->GetPropertyValue_InContainer(&Actor) == 5 &&
               Asset->GetPropertyValue_InContainer(&Actor).ToSoftObjectPath() == ObjectPath &&
               Choice->GetPropertyValue_InContainer(&Actor).ToSoftObjectPath() == ClassPath &&
               Mesh->GetPropertyValue_InContainer(&Actor).ToSoftObjectPath() == (ObjectPath.IsNull() ? Empty : Cube) &&
               Subclass->GetPropertyValue_InContainer(&Actor).ToSoftObjectPath() == (ClassPath.IsNull() ? Empty : Optional) &&
               Previous->GetPropertyValue_InContainer(Data).ToSoftObjectPath() == ObjectPath &&
               Echoed->GetPropertyValue_InContainer(Data).ToSoftObjectPath() == ClassPath &&
               Result->GetPropertyValue_InContainer(Data).ToSoftObjectPath() == ClassPath &&
               !Unloaded.ResolveObject() && !Optional.ResolveObject();
    };
    return Invoke(LiftAsset, LiftClass, Empty) && Invoke(Unloaded, Optional, LiftAsset) && Invoke(Empty, Empty, Unloaded);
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
            return Fail(FString::Printf(TEXT("Timed out in ShiftSoft stage %d."), int32(Stage)));
        if (FUnrealNetActions::IsBusy())
            return false;
        if (Stage == EStage::Stop)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            Test.AddInfo(bNative ? TEXT("Verified ShiftSoft Native.") : TEXT("Verified ShiftSoft Dynamic."));
            return true;
        }
        UClass* Type = Resolve(bNative);
        if (!IsValid(Type) || Type->HasAnyClassFlags(CLASS_Native) != bNative || !Type->IsChildOf<AActor>())
            return Fail(TEXT("Expected the selected native or dynamic ShiftSoft actor."));
        if (Stage == EStage::Compile)
        {
            if (!bNative && !FUnrealNetActions::Succeeded())
                return Fail(TEXT("Failed to compile the dynamic soft reference actor."));
            UWorld* World = GEditor->GetEditorWorldContext().World();
            FActorSpawnParameters Params;
            Params.ObjectFlags = RF_Transient | RF_NonPIEDuplicateTransient | RF_Transactional;
            Params.bCreateActorPackage = false;
            if (!World || !World->SpawnActor<AActor>(Type, FVector::ZeroVector, FRotator::ZeroRotator, Params))
                return Fail(TEXT("Could not place the ShiftSoft actor."));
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
        const auto* Marker = FindFProperty<FIntProperty>(Type, TEXT("SoftStage"));
        if (!It || !Marker)
            return Fail(TEXT("Missing ShiftSoft actor or marker in PIE."));
        if (Marker->GetPropertyValue_InContainer(*It) == 0)
            return false;
        if (!Verify(**It, **Lab))
            return Fail(FString::Printf(TEXT("Soft reference property or function check failed at managed stage %d."),
                                        Marker->GetPropertyValue_InContainer(*It)));
        FEndPlayMapCommand().Update();
        Stage = EStage::Stop;
        return false;
    }
};
} // namespace UnrealNetShiftSoft

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftSoftTest, "UnrealNet.Editor.ShiftSoft",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftSoftTest::RunTest(const FString&)
{
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftSoft="), Mode))
    {
        AddInfo(TEXT("Skipped. Run Test-ShiftSoft.ps1 with a temporary PowerShiftManaged project."));
        return true;
    }
    const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    const bool bNative = Mode == TEXT("Native");
    if ((!bNative && Mode != TEXT("Dynamic")) || !Project.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Project / TEXT("Managed/AShiftSoftProbe.cs")))
    {
        AddError(TEXT("Start Test-ShiftSoft.ps1 in a clean temporary PowerShiftManaged project."));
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
        AddError(TEXT("Cannot load Calibration or start the ShiftSoft compile."));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(UnrealNetShiftSoft::FCheck(*this, bNative));
    return true;
}

#endif
