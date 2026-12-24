#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetReflection.h"

#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftPreview
{
constexpr TCHAR ManagedName[] = TEXT("PowerShiftManaged.AShiftPreviewProbe");
constexpr TCHAR ParentPath[] = TEXT("/Game/UnrealNet/Generated/CS_ShiftPreviewProbe");
constexpr TCHAR ChildPath[] = TEXT("/Game/UnrealNet/BP_ShiftPreviewProbe");
constexpr TCHAR MapPath[] = TEXT("/Game/UnrealNet/Tests/ShiftPreviewDefaults");

FString LevelFilename()
{
    return FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
}

bool CheckParts(AActor* Actor, float Scale, bool bChanged)
{
    const auto* Root = Actor->GetRootComponent();
    const auto* Field = FindFProperty<FObjectProperty>(Actor->GetClass(), TEXT("Marker"));
    const auto* Marker = Field ? Cast<USceneComponent>(Field->GetObjectPropertyValue_InContainer(Actor)) : nullptr;
    const auto* LightScale = FindFProperty<FFloatProperty>(Actor->GetClass(), TEXT("LightScale"));
    if (!IsValid(Root) || Root->GetFName() != TEXT("PreviewRoot") || !IsValid(Marker) ||
        Marker->GetAttachParent() != Root || !LightScale || LightScale->GetPropertyValue_InContainer(Actor) != Scale)
        return false;
    const USceneComponent* Rig = nullptr;
    const UStaticMeshComponent* Block = nullptr;
    const UPointLightComponent* Lamp = nullptr;
    TInlineComponentArray<USceneComponent*> Parts(Actor);
    for (const auto* Part : Parts)
    {
        if (!Part->ComponentHasTag(TEXT("UnrealNet.EditorPreview")))
            continue;
        if (!Part->HasAnyFlags(RF_Transient) || !Part->IsRegistered() || !Part->ComponentHasTag(TEXT("ShiftProbePart")))
            return false;
        if (!Rig && Part->ComponentHasTag(TEXT("Rig")))
            Rig = Part;
        else if (!Block && Part->ComponentHasTag(TEXT("Block")))
            Block = Cast<UStaticMeshComponent>(Part);
        else if (!Lamp && Part->ComponentHasTag(TEXT("Lamp")))
            Lamp = Cast<UPointLightComponent>(Part);
        else
            return false; // A refresh must replace every old preview component.
    }
    return Rig && Rig->GetAttachParent() == Root && Block && Block->GetAttachParent() == Rig && Block->GetStaticMesh() &&
           Block->GetRelativeLocation().Equals(FVector(bChanged ? 50 : 25, 0, 0)) &&
           Lamp && Lamp->GetAttachParent() == Rig && Lamp->Intensity == (bChanged ? 300.f : 125.f) * Scale;
}

struct FProbe
{
    AActor* Base = nullptr;
    AActor* Derived = nullptr;

    bool Resolve(UWorld* World, bool bSpawn)
    {
        UClass* Parent = FUnrealNetReflection::Find(ManagedName);
        auto* Child = LoadObject<UBlueprint>(nullptr, TEXT("/Game/UnrealNet/BP_ShiftPreviewProbe.BP_ShiftPreviewProbe"));
        if (!World || !IsValid(Parent) || Parent->GetOutermost()->GetName() != ParentPath || !IsValid(Child) ||
            Child->Status == BS_Error || !Child->GeneratedClass || Child->GeneratedClass->GetSuperClass() != Parent)
            return false;
        if (bSpawn)
        {
            FActorSpawnParameters Params;
            Params.bCreateActorPackage = false;
            Base = World->SpawnActor<AActor>(Parent, FVector::ZeroVector, FRotator::ZeroRotator, Params);
            Derived = World->SpawnActor<AActor>(Child->GeneratedClass, FVector(200, 0, 0), FRotator::ZeroRotator, Params);
            return Base && Derived;
        }
        for (TActorIterator<AActor> It(World, Parent); It; ++It)
        {
            if (!Base && It->GetClass() == Parent)
                Base = *It;
            else if (!Derived && It->GetClass() == Child->GeneratedClass)
                Derived = *It;
            else
                return false;
        }
        return Base && Derived;
    }

    bool ChangeScale()
    {
        auto* Scale = FindFProperty<FFloatProperty>(Derived->GetClass(), TEXT("LightScale"));
        if (!Scale)
            return false;
        // Use the Details panel's notification path. Never call BuildScenePreview directly.
        Derived->Modify();
        Derived->PreEditChange(Scale);
        Scale->SetPropertyValue_InContainer(Derived, 2.f);
        FPropertyChangedEvent Event(Scale, EPropertyChangeType::ValueSet);
        Derived->PostEditChangeProperty(Event);
        return true;
    }
};

class FCheckPreview final : public IAutomationLatentCommand
{
    enum class EStage { Create, Edit, Refresh, Reopen, Loaded };
    FAutomationTestBase& Test;
    FString Source;
    EStage Stage;
    double Deadline = FPlatformTime::Seconds() + 120.0;

    bool Fail(const FString& Error)
    {
        Test.AddError(FString::Printf(TEXT("Preview stage %d: %s"), int32(Stage), *Error));
        return true;
    }

  public:
    FCheckPreview(FAutomationTestBase& InTest, FString InSource, bool bReopen)
        : Test(InTest), Source(MoveTemp(InSource)), Stage(bReopen ? EStage::Reopen : EStage::Create)
    {
    }

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out waiting for the C# editor."));
        if (FUnrealNetActions::IsBusy())
            return false;
        if (Stage == EStage::Reopen)
        {
            UWorld* Loaded = UEditorLoadingAndSavingUtils::LoadMap(LevelFilename());
            if (!Loaded || Loaded->GetOutermost()->GetName() != MapPath)
                return Fail(TEXT("Cannot reopen the saved preview map."));
            Stage = EStage::Loaded;
            return false;
        }
        if ((Stage == EStage::Create || Stage == EStage::Refresh) && !FUnrealNetActions::Succeeded())
            return Fail(TEXT("C# compile failed. Check LogUnrealNetEditor."));
        UWorld* World = GEditor->GetEditorWorldContext().World();
        FProbe Probe;
        if (Stage == EStage::Create)
        {
            UClass* Type = FUnrealNetReflection::Find(ManagedName);
            if (!Type || Type->GetOutermost() != GetTransientPackage())
                return Fail(TEXT("Expected an unsaved C# preview class."));
            FString Error;
            if (!FUnrealNetReflection::Persist(TEXT("AShiftPreviewProbe"), Error))
                return Fail(Error);
            if (!Probe.Resolve(World, true) || !CheckParts(Probe.Base, 1.f, false) ||
                !CheckParts(Probe.Derived, 1.f, false) || !Probe.ChangeScale())
                return Fail(TEXT("Missing initial preview or editable LightScale."));
            Stage = EStage::Edit;
            return false;
        }
        const bool bChanged = Stage != EStage::Edit;
        if (!Probe.Resolve(World, false) || !CheckParts(Probe.Base, 1.f, bChanged) ||
            !CheckParts(Probe.Derived, 2.f, bChanged))
            return Fail(TEXT("Unexpected preview hierarchy, duplicate components, mesh position or scaled intensity."));
        if (Stage == EStage::Edit)
        {
            // A method-only change leaves the registered type layout untouched.
            FString Code;
            if (!FFileHelper::LoadFileToString(Code, *Source) ||
                Code.ReplaceInline(TEXT("power = 125"), TEXT("power = 300"), ESearchCase::CaseSensitive) != 1 ||
                Code.ReplaceInline(TEXT("offset = 25"), TEXT("offset = 50"), ESearchCase::CaseSensitive) != 1 ||
                !FFileHelper::SaveStringToFile(Code, *Source, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
                !FUnrealNetActions::Start(TEXT("compile")))
                return Fail(TEXT("Cannot recompile the modified preview factory."));
            Stage = EStage::Refresh;
            Deadline = FPlatformTime::Seconds() + 120.0;
            return false;
        }
        if (Stage == EStage::Refresh)
        {
            World->MarkPackageDirty();
            if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(LevelFilename()), true) ||
                !UEditorLoadingAndSavingUtils::SaveMap(World, MapPath))
                return Fail(TEXT("Could not save the preview map."));
            Test.AddInfo(TEXT("Verified ShiftPreview Preview."));
        }
        else
            Test.AddInfo(TEXT("Verified ShiftPreview PreviewReopen."));
        return true;
    }
};
} // namespace UnrealNetShiftPreview

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftPreviewTest, "UnrealNet.Editor.ShiftPreview",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftPreviewTest::RunTest(const FString&)
{
    using namespace UnrealNetShiftPreview;
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftPreview="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftPreview.ps1 with a prepared temporary project."));
        return true;
    }
    const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    const FString Source = Folder / TEXT("Managed/AShiftPreviewProbe.cs");
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    const bool bReopen = Mode == TEXT("PreviewReopen");
    if ((!bReopen && Mode != TEXT("Preview")) || !Folder.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Source))
    {
        AddError(TEXT("Use a clean temporary out/.../PowerShiftManaged editor with the preview probe."));
        return false;
    }
    if (!bReopen && (FPackageName::DoesPackageExist(ParentPath) || FPackageName::DoesPackageExist(ChildPath) ||
                    FPaths::FileExists(LevelFilename()) || !FAutomationEditorCommonUtils::CreateNewMap() ||
                    GEditor->GetEditorWorldContext().World()->IsPartitionedWorld() ||
                    !FUnrealNetActions::Start(TEXT("compile"))))
    {
        AddError(TEXT("Cannot start preview registration. Use unused paths and a non-partitioned map."));
        return false;
    }
    AddCommand(new FCheckPreview(*this, Source, bReopen));
    return true;
}

#endif
