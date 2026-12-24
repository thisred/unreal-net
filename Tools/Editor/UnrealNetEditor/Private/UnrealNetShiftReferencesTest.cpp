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

namespace UnrealNetShiftReferences
{
constexpr TCHAR ManagedName[] = TEXT("PowerShiftManaged.AShiftReferencesProbe");
constexpr TCHAR ParentPath[] = TEXT("/Game/UnrealNet/Generated/CS_ShiftReferencesProbe");
constexpr TCHAR ChildPath[] = TEXT("/Game/UnrealNet/BP_ShiftReferencesProbe");
constexpr TCHAR MapPath[] = TEXT("/Game/UnrealNet/Tests/ShiftReferencesDefaults");

FString LevelFilename()
{
    return FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
}

struct FProbe
{
    UClass* Native = LoadClass<AActor>(nullptr, TEXT("/Script/OrbitBridge.ShiftNativeAnchor"));
    UClass* Parent = FUnrealNetReflection::Find(ManagedName);
    UClass* Child = nullptr;
    const FObjectProperty* Link = nullptr;
    const FStructProperty* Saved = nullptr;
    const FObjectProperty* Target = nullptr;

    bool Resolve(bool bChanged)
    {
        const auto* Asset = LoadObject<UBlueprint>(nullptr, TEXT("/Game/UnrealNet/BP_ShiftReferencesProbe.BP_ShiftReferencesProbe"));
        if (!IsValid(Native) || !Native->HasAnyClassFlags(CLASS_Native) ||
            FPackageName::DoesPackageExist(TEXT("/Game/UnrealNet/Generated/CS_ShiftNativeAnchor")) ||
            FPackageName::DoesPackageExist(TEXT("/Game/UnrealNet/BP_ShiftNativeAnchor")) ||
            !IsValid(Parent) || Parent->GetOutermost()->GetName() != ParentPath ||
            !IsValid(Asset) || Asset->Status == BS_Error || !Asset->GeneratedClass ||
            Asset->GeneratedClass->GetSuperClass() != Parent)
            return false;
        Child = Asset->GeneratedClass;
        const auto* Revision = FindFProperty<FIntProperty>(Parent, TEXT("ReferenceRevision"));
        if (bChanged != bool(Revision) || (Revision && Revision->GetPropertyValue_InContainer(Parent->GetDefaultObject()) != 23))
            return false;
        Link = FindFProperty<FObjectProperty>(Parent, TEXT("Link"));
        Saved = FindFProperty<FStructProperty>(Parent, TEXT("SavedLink"));
        if (!Saved || !Saved->Struct || Saved->Struct->GetOutermost()->GetName() !=
            TEXT("/Game/UnrealNet/Generated/Structs/UE_FShiftAnchorLink"))
            return false;
        for (TFieldIterator<FProperty> It(Saved->Struct); It; ++It)
            if (Saved->Struct->GetAuthoredNameForField(*It) == TEXT("Target"))
                Target = CastField<FObjectProperty>(*It);
        const auto* Function = Parent->FindFunctionByName(TEXT("ResolveAnchor"));
        const auto* Input = Function ? FindFProperty<FObjectProperty>(Function, TEXT("Candidate")) : nullptr;
        const auto* Output = Function ? CastField<FObjectProperty>(Function->GetReturnProperty()) : nullptr;
        return Link && Link->PropertyClass == Native && Target && Target->PropertyClass == Native &&
               Input && Input->PropertyClass == Native && Output && Output->PropertyClass == Native;
    }

    bool Check(UWorld* World, bool bCreate)
    {
        if (bCreate)
        {
            FActorSpawnParameters Params;
            Params.bCreateActorPackage = false;
            const auto Spawn = [&](UClass* Type, double X)
            {
                return World->SpawnActor<AActor>(Type, FVector(X, 0, 0), FRotator::ZeroRotator, Params);
            };
            auto* Left = Spawn(Native, -300);
            auto* Right = Spawn(Native, 300);
            if (!Left || !Right || !Spawn(Parent, 0) || !Spawn(Child, 150))
                return false;
            Left->Tags.Add(TEXT("Shift.Left"));
            Right->Tags.Add(TEXT("Shift.Right"));
            World->MarkPackageDirty();
        }
        AActor* Left = nullptr;
        AActor* Right = nullptr;
        for (TActorIterator<AActor> It(World, Native); It; ++It)
        {
            if (It->ActorHasTag(TEXT("Shift.Left")) && !Left)
                Left = *It;
            else if (It->ActorHasTag(TEXT("Shift.Right")) && !Right)
                Right = *It;
            else
                return false;
        }
        if (!Left || !Right || Left == Right)
            return false;
        bool bBase = false;
        bool bChild = false;
        for (TActorIterator<AActor> It(World, Parent); It; ++It)
        {
            const bool bDerived = It->GetClass() == Child;
            if (bDerived ? bChild : (bBase || It->GetClass() != Parent))
                return false;
            (bDerived ? bChild : bBase) = true;
            // Reversed pairs catch a stale, cleared or aliased nested reference.
            AActor* Direct = bDerived ? Right : Left;
            AActor* Nested = bDerived ? Left : Right;
            void* Data = Saved->ContainerPtrToValuePtr<void>(*It);
            if (bCreate)
            {
                Link->SetObjectPropertyValue_InContainer(*It, Direct);
                Target->SetObjectPropertyValue_InContainer(Data, Nested);
            }
            if (Link->GetObjectPropertyValue_InContainer(*It) != Direct ||
                Target->GetObjectPropertyValue_InContainer(Data) != Nested)
                return false;
        }
        return bBase && bChild;
    }
};

class FCheckReferences final : public IAutomationLatentCommand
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
    FCheckReferences(FAutomationTestBase& InTest, FString InSource) : Test(InTest), Source(MoveTemp(InSource)) {}

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out compiling AShiftReferencesProbe."));
        if (FUnrealNetActions::IsBusy())
            return false;
        UWorld* World = GEditor->GetEditorWorldContext().World();
        if (!World || !FUnrealNetActions::Succeeded())
            return Fail(TEXT("C# compile failed. Check LogUnrealNetEditor."));
        FProbe Probe;
        if (!bChanged)
        {
            if (!Probe.Parent || Probe.Parent->GetOutermost() != GetTransientPackage())
                return Fail(TEXT("Expected an unsaved dynamic reference consumer."));
            FString Error;
            if (!FUnrealNetReflection::Persist(TEXT("AShiftReferencesProbe"), Error))
                return Fail(Error);
            Probe.Parent = FUnrealNetReflection::Find(ManagedName);
            if (!Probe.Resolve(false) || !Probe.Check(World, true))
                return Fail(TEXT("Cannot assign native references to the persisted class and struct."));
            FString Code;
            if (!FFileHelper::LoadFileToString(Code, *Source) ||
                Code.ReplaceInline(TEXT("// NEXT: "), TEXT(""), ESearchCase::CaseSensitive) != 1 ||
                !FFileHelper::SaveStringToFile(Code, *Source, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ||
                !FUnrealNetActions::Start(TEXT("compile")))
                return Fail(TEXT("Could not recompile the native reference consumer."));
            bChanged = true;
            Deadline = FPlatformTime::Seconds() + 120.0;
            return false;
        }
        if (!Probe.Resolve(true) || !Probe.Check(World, false) ||
            !IFileManager::Get().MakeDirectory(*FPaths::GetPath(LevelFilename()), true) ||
            !UEditorLoadingAndSavingUtils::SaveMap(World, MapPath))
            return Fail(TEXT("Lost native references during recompile or level save."));
        Test.AddInfo(TEXT("Verified ShiftReferences References."));
        return true;
    }
};
} // namespace UnrealNetShiftReferences

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetShiftReferencesTest, "UnrealNet.Editor.ShiftReferences",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetShiftReferencesTest::RunTest(const FString&)
{
    using namespace UnrealNetShiftReferences;
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetShiftReferences="), Mode))
    {
        AddInfo(TEXT("Skipped. Use Test-ShiftReferences.ps1 with a prepared temporary project."));
        return true;
    }
    const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    const FString Source = Folder / TEXT("Managed/AShiftReferencesProbe.cs");
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if (!Folder.Contains(TEXT("/out/")) || FCString::Strcmp(FApp::GetProjectName(), TEXT("PowerShiftManaged")) != 0 ||
        !GEditor || GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty() ||
        !FPaths::FileExists(Source))
    {
        AddError(TEXT("Use a clean temporary out/.../PowerShiftManaged editor with the probe source."));
        return false;
    }
    if (Mode == TEXT("ReferencesReopen"))
    {
        UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(LevelFilename());
        FProbe Probe;
        if (!World || World->GetOutermost()->GetName() != MapPath || !Probe.Resolve(true) || !Probe.Check(World, false))
        {
            AddError(TEXT("Could not restore native references after reopening the map."));
            return false;
        }
        AddInfo(TEXT("Verified ShiftReferences ReferencesReopen."));
        return true;
    }
    if (Mode != TEXT("References") || FPackageName::DoesPackageExist(ParentPath) ||
        FPackageName::DoesPackageExist(ChildPath) || FPaths::FileExists(LevelFilename()) ||
        !FAutomationEditorCommonUtils::CreateNewMap() || GEditor->GetEditorWorldContext().World()->IsPartitionedWorld() ||
        !FUnrealNetActions::Start(TEXT("compile")))
    {
        AddError(TEXT("Cannot start native reference registration. Use unused paths and a non-partitioned map."));
        return false;
    }
    AddCommand(new FCheckReferences(*this, Source));
    return true;
}

#endif
