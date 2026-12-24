#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetReflection.h"

#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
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
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"

namespace UnrealNetShiftPicker
{
constexpr TCHAR ManagedName[] = TEXT("PowerShiftManaged.AShiftPickerProbe");
constexpr TCHAR ParentPath[] = TEXT("/Game/UnrealNet/Generated/CS_ShiftPickerProbe");
constexpr TCHAR ChildPath[] = TEXT("/Game/UnrealNet/BP_ShiftPickerProbe");
constexpr TCHAR MapPath[] = TEXT("/Game/UnrealNet/Tests/ShiftPickerDefaults");

FString LevelFilename()
{
    return FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
}

struct FProbe
{
    UClass* Parent = nullptr;
    UBlueprint* Child = nullptr;
    FString Guids;

    // Exercise the same assets as BP_Calibration, without mutating the sample Blueprints.
    struct FSlot
    {
        FName Name;
        UClass* Selection;
        FClassProperty* Property = nullptr;
    };
    FSlot Slots[3] = {
        {TEXT("RulesClass"), LoadClass<AActor>(nullptr, TEXT("/Game/PowerShift/Blueprints/BP_Rules.BP_Rules_C"))},
        {TEXT("GateClass"), LoadClass<AActor>(nullptr, TEXT("/Game/PowerShift/Blueprints/BP_Lift.BP_Lift_C"))},
        {TEXT("AnyClass"), LoadClass<AActor>(nullptr, TEXT("/Game/PowerShift/Blueprints/BP_Calibration.BP_Calibration_C"))}
    };

    bool Resolve(bool bChanged)
    {
        Parent = FUnrealNetReflection::Find(ManagedName);
        Child = LoadObject<UBlueprint>(nullptr, TEXT("/Game/UnrealNet/BP_ShiftPickerProbe.BP_ShiftPickerProbe"));
        auto* Asset = Parent ? Cast<UBlueprint>(Parent->ClassGeneratedBy) : nullptr;
        if (!Asset || Parent->GetOutermost()->GetName() != ParentPath || !IsValid(Child) || Child->Status == BS_Error ||
            !Child->GeneratedClass || Child->ParentClass != Parent || Child->GeneratedClass->GetSuperClass() != Parent)
            return false;
        const auto* Revision = FindFProperty<FIntProperty>(Parent, TEXT("PickerRevision"));
        if (bChanged != bool(Revision) || (Revision && Revision->GetPropertyValue_InContainer(Parent->GetDefaultObject()) != 37))
            return false;
        Guids.Reset();
        for (auto& Slot : Slots)
        {
            Slot.Property = FindFProperty<FClassProperty>(Parent, Slot.Name);
            const FGuid Id = FBlueprintEditorUtils::FindMemberVariableGuidByName(Asset, Slot.Name);
            if (!IsValid(Slot.Selection) || !Slot.Property || !Id.IsValid() || Slot.Property->GetOwnerClass() != Parent ||
                Slot.Property->MetaClass != AActor::StaticClass() ||
                !Slot.Property->HasAllPropertyFlags(CPF_Edit | CPF_BlueprintVisible | CPF_BlueprintReadOnly) ||
                Slot.Property->HasAnyPropertyFlags(CPF_EditConst | CPF_DisableEditOnInstance | CPF_DisableEditOnTemplate) ||
                Slot.Property->GetObjectPropertyValue_InContainer(Parent->GetDefaultObject()))
                return false;
            Guids += Id.ToString(EGuidFormats::Digits);
        }
        return true;
    }

    bool Place(UWorld* World)
    {
        UObject* Defaults = Child->GeneratedClass->GetDefaultObject();
        Defaults->Modify();
        for (const auto& Slot : Slots)
            Slot.Property->SetObjectPropertyValue_InContainer(Defaults, Slot.Selection);
        FBlueprintEditorUtils::MarkBlueprintAsModified(Child);
        FKismetEditorUtilities::CompileBlueprint(Child, EBlueprintCompileOptions::SkipSave);
        if (!Resolve(false))
            return false;
        FActorSpawnParameters Params;
        Params.bCreateActorPackage = false;
        auto* Base = World->SpawnActor<AActor>(Parent, FVector::ZeroVector, FRotator::ZeroRotator, Params);
        auto* Derived = World->SpawnActor<AActor>(Child->GeneratedClass, FVector(200, 0, 0), FRotator::ZeroRotator, Params);
        if (!Base || !Derived)
            return false;
        for (const auto& Slot : Slots)
        {
            if (Slot.Property->GetObjectPropertyValue_InContainer(Derived) != Slot.Selection)
                return false;
            Slot.Property->SetObjectPropertyValue_InContainer(Base, Slot.Selection);
        }
        // Keep one inherited value, replace one with its native parent and clear one explicitly.
        Slots[0].Property->SetObjectPropertyValue_InContainer(Derived, Slots[0].Selection->GetSuperClass());
        Slots[1].Property->SetObjectPropertyValue_InContainer(Derived, nullptr);
        World->MarkPackageDirty();
        return true;
    }

    bool Check(FAutomationTestBase& Test, UWorld* World)
    {
        AActor* Base = nullptr;
        AActor* Derived = nullptr;
        for (TActorIterator<AActor> It(World, Parent); It; ++It)
        {
            if (It->GetClass() == Parent && !Base)
                Base = *It;
            else if (It->GetClass() == Child->GeneratedClass && !Derived)
                Derived = *It;
            else
                return false;
        }
        if (!Base || !Derived)
            return false;
        const auto* Defaults = Child->GeneratedClass->GetDefaultObject();
        for (const auto& Slot : Slots)
        {
            UClass* Expected = Slot.Selection;
            if (Slot.Name == TEXT("RulesClass"))
                Expected = Slot.Selection->GetSuperClass();
            else if (Slot.Name == TEXT("GateClass"))
                Expected = nullptr;
            if (Slot.Property->GetObjectPropertyValue_InContainer(Defaults) != Slot.Selection ||
                Slot.Property->GetObjectPropertyValue_InContainer(Base) != Slot.Selection ||
                Slot.Property->GetObjectPropertyValue_InContainer(Derived) != Expected)
            {
                Test.AddError(TEXT("Unexpected class selection for ") + Slot.Name.ToString());
                return false;
            }
        }
        return true;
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

class FCheckPickers final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    FString Source;
    double Deadline = FPlatformTime::Seconds() + 120.0;
    FString OriginalGuids;

    bool Fail(const FString& Error)
    {
        Test.AddError(Error);
        return true;
    }

  public:
    FCheckPickers(FAutomationTestBase& InTest, FString InSource) : Test(InTest), Source(MoveTemp(InSource)) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out compiling AShiftPickerProbe."));
        if (FUnrealNetActions::IsBusy())
            return false;
        UWorld* World = GEditor->GetEditorWorldContext().World();
        if (!World || !FUnrealNetActions::Succeeded())
            return Fail(TEXT("C# compile failed. Check LogUnrealNetEditor."));
        FProbe Probe;
        if (OriginalGuids.IsEmpty())
        {
            UClass* Type = FUnrealNetReflection::Find(ManagedName);
            if (!Type || Type->GetOutermost() != GetTransientPackage())
                return Fail(TEXT("Expected an unsaved dynamic C# class picker."));
            FString Error;
            if (!FUnrealNetReflection::Persist(TEXT("AShiftPickerProbe"), Error))
                return Fail(Error);
            if (!Probe.Resolve(false) || !Probe.Place(World) || !Probe.Check(Test, World))
                return Fail(TEXT("Cannot set PowerShift class selections."));
            FString Code;
            if (!FFileHelper::LoadFileToString(Code, *Source) ||
                Code.ReplaceInline(TEXT("// NEXT: "), TEXT(""), ESearchCase::CaseSensitive) != 1 ||
                !FFileHelper::SaveStringToFile(Code, *Source, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
                !FUnrealNetActions::Start(TEXT("compile")))
                return Fail(TEXT("Could not change and recompile class selections."));
            OriginalGuids = Probe.Guids;
            Deadline = FPlatformTime::Seconds() + 120.0;
            return false;
        }
        if (!Probe.Resolve(true) || Probe.Guids != OriginalGuids || !Probe.Check(Test, World) || !Probe.Save(World))
            return Fail(TEXT("Lost class selections or variable identity on recompile."));
        Test.AddInfo(TEXT("Picker GUIDs ") + Probe.Guids);
        Test.AddInfo(TEXT("Verified ShiftPicker Picker."));
        return true;
    }
};
} // namespace UnrealNetShiftPicker

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftPickerTest, "UnrealNet.Editor.ShiftPicker",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftPickerTest::RunTest(const FString&)
{
    using namespace UnrealNetShiftPicker;
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftPicker="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftPicker.ps1 with a prepared temporary project."));
        return true;
    }
    const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    const FString Source = Folder / TEXT("Managed/AShiftPickerProbe.cs");
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (!Folder.Contains(TEXT("/out/")) || FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Source))
    {
        AddError(TEXT("Use a clean temporary out/.../PowerShiftManaged editor with the probe source."));
        return false;
    }
    if (Mode == TEXT("PickerReopen"))
    {
        UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(LevelFilename());
        FProbe Probe;
        if (!World || World->GetOutermost()->GetName() != MapPath || !Probe.Resolve(true) || !Probe.Check(*this, World))
        {
            AddError(TEXT("Could not restore PowerShift class selections."));
            return false;
        }
        AddInfo(TEXT("Picker GUIDs ") + Probe.Guids);
        AddInfo(TEXT("Verified ShiftPicker PickerReopen."));
        return true;
    }
    if (Mode != TEXT("Picker") || FPackageName::DoesPackageExist(ParentPath) ||
        FPackageName::DoesPackageExist(ChildPath) || FPaths::FileExists(LevelFilename()) ||
        !FAutomationEditorCommonUtils::CreateNewMap() || GEditor->GetEditorWorldContext().World()->IsPartitionedWorld() ||
        !FUnrealNetActions::Start(TEXT("compile")))
    {
        AddError(TEXT("Cannot start ShiftPicker actor registration. Use unused paths and a non-partitioned map."));
        return false;
    }
    AddCommand(new FCheckPickers(*this, Source));
    return true;
}

#endif
