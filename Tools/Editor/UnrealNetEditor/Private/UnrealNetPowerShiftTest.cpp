#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetReflection.h"

#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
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
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"

namespace UnrealNetPowerShift
{
constexpr TCHAR ManagedName[] = TEXT("PowerShiftManaged.ADefaultsProbe");
constexpr TCHAR ParentPath[] = TEXT("/Game/UnrealNet/Generated/CS_DefaultsProbe");
constexpr TCHAR ChildPath[] = TEXT("/Game/UnrealNet/BP_DefaultsProbe");
constexpr TCHAR MapPath[] = TEXT("/Game/UnrealNet/Tests/PowerShiftDefaults");

FString LevelFilename()
{
    return FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
}

bool CheckActor(FAutomationTestBase& Test, AActor* Actor, bool bChanged, bool bChild)
{
    if (!IsValid(Actor))
        return false;
    const bool bInstance = !Actor->HasAnyFlags(RF_ClassDefaultObject);
    const auto* Bridge = Cast<UOrbitScriptComponent>(Actor->GetDefaultSubobjectByName(TEXT("OrbitActorBridge")));
    const ETickingGroup Group = bChanged ? TG_PostPhysics : TG_PrePhysics;
    const ETickingGroup ActorGroup = bChild ? (bInstance ? TG_DuringPhysics : TG_PostUpdateWork) : Group;
    TArray<FName> Tags{bChanged ? TEXT("Lab.Changed") : TEXT("Lab.Probe"),
                      bChild ? TEXT("Probe.Child") : TEXT("Probe.Static")};
    if (bChild && bInstance)
        Tags.Add(TEXT("Probe.Instance"));
    if (!IsValid(Bridge) || Actor->Tags != Tags || Actor->PrimaryActorTick.TickGroup != ActorGroup ||
        Bridge->PrimaryComponentTick.TickGroup != Group)
    {
        Test.AddError(FString::Printf(TEXT("%s: unexpected tags [%s], actor tick %d or bridge tick %d."),
                                     *Actor->GetPathName(), *FString::JoinBy(Actor->Tags, TEXT(", "),
                                         [](FName Tag) { return Tag.ToString(); }),
                                     int32(Actor->PrimaryActorTick.TickGroup),
                                     Bridge ? int32(Bridge->PrimaryComponentTick.TickGroup) : -1));
        return false;
    }
    // Blueprint SCS templates turn into actual scene components only on an instance.
    if (!bInstance)
        return true;
    const auto* Root = Actor->GetRootComponent();
    const auto* Field = FindFProperty<FObjectProperty>(Actor->GetClass(), TEXT("ProbeMarker"));
    const auto* Marker = Field ? Cast<USceneComponent>(Field->GetObjectPropertyValue_InContainer(Actor)) : nullptr;
    return IsValid(Root) && Root->GetFName() == TEXT("FacilityRoot") && IsValid(Marker) &&
           Marker->GetOwner() == Actor && Marker->GetAttachParent() == Root &&
           Actor->GetActorLocation().Equals(bChild ? FVector(200, 0, 0) : FVector::ZeroVector);
}

bool CheckParent(FAutomationTestBase& Test, UClass* Type, bool bChanged)
{
    const auto* Asset = Type ? Cast<UBlueprint>(Type->ClassGeneratedBy) : nullptr;
    const auto* Script = Asset ? Asset->SimpleConstructionScript.Get() : nullptr;
    const auto* Root = Script ? Script->FindSCSNode(TEXT("FacilityRoot")) : nullptr;
    const auto* Marker = Script ? Script->FindSCSNode(TEXT("ProbeMarker")) : nullptr;
    return Root && Marker && Root->ComponentClass == USceneComponent::StaticClass() &&
           IsValid(Root->ComponentTemplate) && IsValid(Marker->ComponentTemplate) &&
           Root->GetChildNodes().Contains(Marker) && CheckActor(Test, Type->GetDefaultObject<AActor>(), bChanged, false);
}

struct FProbe
{
    UClass* Parent = nullptr;
    UBlueprint* Child = nullptr;

    bool Resolve()
    {
        Parent = FUnrealNetReflection::Find(ManagedName);
        Child = LoadObject<UBlueprint>(nullptr, TEXT("/Game/UnrealNet/BP_DefaultsProbe.BP_DefaultsProbe"));
        return IsValid(Parent) && Parent->GetOutermost()->GetName() == ParentPath && IsValid(Child) &&
               Child->Status != BS_Error && Child->GeneratedClass && Child->ParentClass == Parent &&
               Child->GeneratedClass->GetSuperClass() == Parent;
    }

    bool Place(UWorld* World)
    {
        // Differentiate inherited C# defaults, Blueprint edits and instance-only edits.
        auto* Defaults = Child->GeneratedClass->GetDefaultObject<AActor>();
        Defaults->Modify();
        Defaults->Tags.Remove(TEXT("Probe.Static"));
        Defaults->Tags.Add(TEXT("Probe.Child"));
        Defaults->SetTickGroup(TG_PostUpdateWork);
        FBlueprintEditorUtils::MarkBlueprintAsModified(Child);
        FKismetEditorUtilities::CompileBlueprint(Child, EBlueprintCompileOptions::SkipSave);
        if (!Resolve())
            return false;
        FActorSpawnParameters Params;
        Params.bCreateActorPackage = false;
        if (!World->SpawnActor<AActor>(Parent, FVector::ZeroVector, FRotator::ZeroRotator, Params))
            return false;
        auto* Instance = World->SpawnActor<AActor>(Child->GeneratedClass, FVector(200, 0, 0), FRotator::ZeroRotator, Params);
        if (!Instance)
            return false;
        Instance->Tags.Add(TEXT("Probe.Instance"));
        Instance->SetTickGroup(TG_DuringPhysics);
        World->MarkPackageDirty();
        return true;
    }

    bool Check(FAutomationTestBase& Test, UWorld* World, bool bChanged)
    {
        if (!CheckParent(Test, Parent, bChanged) ||
            !CheckActor(Test, Child->GeneratedClass->GetDefaultObject<AActor>(), bChanged, true))
            return false;
        AActor* BaseActor = nullptr;
        AActor* DerivedActor = nullptr;
        for (TActorIterator<AActor> It(World, Parent); It; ++It)
        {
            if (It->GetClass() == Parent && !BaseActor)
                BaseActor = *It;
            else if (It->GetClass() == Child->GeneratedClass && !DerivedActor)
                DerivedActor = *It;
            else
                return false;
        }
        return CheckActor(Test, BaseActor, bChanged, false) && CheckActor(Test, DerivedActor, bChanged, true);
    }

    bool Save(UWorld* World)
    {
        FSavePackageArgs Args;
        Args.TopLevelFlags = RF_Public | RF_Standalone;
        const FString File =
            FPackageName::LongPackageNameToFilename(ChildPath, FPackageName::GetAssetPackageExtension());
        return UPackage::SavePackage(Child->GetOutermost(), Child, *File, Args) &&
               IFileManager::Get().MakeDirectory(*FPaths::GetPath(LevelFilename()), true) &&
               UEditorLoadingAndSavingUtils::SaveMap(World, MapPath);
    }
};

class FCheckActorDefaults final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    FString Source;
    double Deadline = FPlatformTime::Seconds() + 120.0;
    bool bChanged = false;

    bool Fail(const FString& Error)
    {
        Test.AddError(Error);
        return true;
    }

  public:
    FCheckActorDefaults(FAutomationTestBase& InTest, FString InSource) : Test(InTest), Source(MoveTemp(InSource)) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out compiling ADefaultsProbe."));
        if (FUnrealNetActions::IsBusy())
            return false;
        UWorld* World = GEditor->GetEditorWorldContext().World();
        if (!World || !FUnrealNetActions::Succeeded())
            return Fail(TEXT("C# compile failed. Check LogUnrealNetEditor."));
        FProbe Probe;
        if (!bChanged)
        {
            UClass* Type = FUnrealNetReflection::Find(ManagedName);
            if (!Type || Type->GetOutermost() != GetTransientPackage() || !CheckParent(Test, Type, false))
                return Fail(TEXT("Expected a new dynamic actor with a named SCS root."));
            FString Error;
            if (!FUnrealNetReflection::Persist(TEXT("ADefaultsProbe"), Error))
                return Fail(Error);
            if (!Probe.Resolve() || !Probe.Place(World) || !Probe.Check(Test, World, false))
                return Fail(TEXT("Invalid initial PowerShift defaults or attachments."));
            FString Code;
            if (!FFileHelper::LoadFileToString(Code, *Source) ||
                Code.ReplaceInline(TEXT("\"Lab.Probe\""), TEXT("\"Lab.Changed\""), ESearchCase::CaseSensitive) != 1 ||
                Code.ReplaceInline(TEXT("ScriptTickGroup.PrePhysics"), TEXT("ScriptTickGroup.PostPhysics"),
                                   ESearchCase::CaseSensitive) != 1 ||
                !FFileHelper::SaveStringToFile(Code, *Source, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
                !FUnrealNetActions::Start(TEXT("compile")))
                return Fail(TEXT("Could not change and recompile actor defaults."));
            bChanged = true;
            Deadline = FPlatformTime::Seconds() + 120.0;
            return false;
        }
        if (!Probe.Resolve() || !Probe.Check(Test, World, true) || !Probe.Save(World))
            return Fail(TEXT("Failed to update or save PowerShift defaults and overrides."));
        Test.AddInfo(TEXT("Verified PowerShift Actor."));
        return true;
    }
};
} // namespace UnrealNetPowerShift

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetPowerShiftTest, "UnrealNet.Editor.PowerShift",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetPowerShiftTest::RunTest(const FString&)
{
    using namespace UnrealNetPowerShift;
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetPowerShift="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-PowerShift.ps1 with a prepared temporary project."));
        return true;
    }
    const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    const FString Source = Folder / TEXT("Managed/ADefaultsProbe.cs");
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (!Folder.Contains(TEXT("/out/")) || FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Source))
    {
        AddError(TEXT("Use a clean temporary out/.../PowerShiftManaged editor with the probe source."));
        return false;
    }
    if (Mode == TEXT("ActorReopen"))
    {
        UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(LevelFilename());
        FProbe Probe;
        if (!World || World->GetOutermost()->GetName() != MapPath || !Probe.Resolve() || !Probe.Check(*this, World, true))
        {
            AddError(TEXT("Could not restore PowerShift actor defaults and overrides."));
            return false;
        }
        AddInfo(TEXT("Verified PowerShift ActorReopen."));
        return true;
    }
    if (Mode != TEXT("Actor") || FPackageName::DoesPackageExist(ParentPath) ||
        FPackageName::DoesPackageExist(ChildPath) || FPaths::FileExists(LevelFilename()) ||
        !FAutomationEditorCommonUtils::CreateNewMap() || GEditor->GetEditorWorldContext().World()->IsPartitionedWorld() ||
        !FUnrealNetActions::Start(TEXT("compile")))
    {
        AddError(TEXT("Cannot start PowerShift actor registration. Use unused paths and a non-partitioned map."));
        return false;
    }
    AddCommand(new FCheckActorDefaults(*this, Source));
    return true;
}

#endif
