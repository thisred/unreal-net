#include "UnrealNetDynamicActor.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "HAL/FileManager.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "OrbitBlueprintComponent.h"
#include "OrbitBlueprintObject.h"
#include "OrbitManagedActor.h"
#include "UObject/ObjectRename.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UnrealNetClassSpec.h"

namespace UnrealNetAssets
{
FString ParentPath(const FUnrealNetClassSpec& Spec)
{
    return TEXT("/Game/UnrealNet/Generated/CS_") + Spec.NativeName.RightChop(1);
}

FString ChildPath(const FUnrealNetClassSpec& Spec)
{
    return TEXT("/Game/UnrealNet/BP_") + Spec.NativeName.RightChop(1);
}

FString DescriptionPath(const FUnrealNetClassSpec& Spec)
{
    return FPackageName::LongPackageNameToFilename(ParentPath(Spec), TEXT(".json"));
}

bool Exists(const FString& Package)
{
    return FindPackage(nullptr, *Package) || FPackageName::DoesPackageExist(Package);
}

UBlueprint* OpenParent(const FUnrealNetClassSpec& Saved, FString& Error)
{
    const FString Path = ParentPath(Saved);
    const FString ObjectPath = Path + TEXT(".") + FPackageName::GetLongPackageAssetName(Path);
    UBlueprint* Asset = LoadObject<UBlueprint>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn);
    UClass* Parent = Saved.ParentClass();
    if (IsValid(Parent) && Parent->IsChildOf(Saved.NativeRoot()) && IsValid(Asset) &&
        Asset->GetOutermost()->GetName() == Path && Asset->Status != BS_Error &&
        Asset->ParentClass == Parent && Asset->GeneratedClass && Asset->GeneratedClass->GetSuperClass() == Parent &&
        Asset->bGenerateAbstractClass == Saved.bAbstract &&
        Asset->GeneratedClass->HasAnyClassFlags(CLASS_Abstract) == Saved.bAbstract)
    {
        const auto Matches = [&Saved](const auto* Defaults)
        {
            return IsValid(Defaults) && Defaults->GetManagedName() == Saved.ManagedName &&
                   Defaults->GetManagedSchema() == Saved.Schema;
        };
        const UObject* Defaults = Asset->GeneratedClass->GetDefaultObject();
        const FUnrealNetClassSpec Declared = Saved.Declared();
        int32 NumVariables = Declared.Fields.Num();
        for (const auto& Method : Declared.Functions)
            NumVariables += Method.Kind == TEXT("Delegate");
        if (Asset->NewVariables.Num() == NumVariables &&
            (Matches(Cast<AOrbitBlueprintActor>(Defaults)) || Matches(Cast<UOrbitBlueprintComponent>(Defaults)) ||
             Matches(Cast<UOrbitBlueprintSceneComponent>(Defaults)) || Matches(Cast<UOrbitBlueprintObject>(Defaults))))
            return Asset;
    }
    Error = TEXT("Generated Blueprint does not match its C# description. Restore both files: ") + Path;
    return nullptr;
}

} // namespace UnrealNetAssets

UPackage* FUnrealNetAssetWrites::NewPackage(const FString& Name)
{
    check(!FindPackage(nullptr, *Name));
    UPackage* Package = CreatePackage(*Name);
    NewPackages.Add(Package);
    return Package;
}

UBlueprint* FUnrealNetAssetWrites::Create(const FString& Package, UClass* Parent, FString& Error)
{
    if (!IsValid(Parent) || !FKismetEditorUtilities::CanCreateBlueprintOfClass(Parent))
    {
        Error = TEXT("Expected a Blueprintable parent for ") + Package;
        return nullptr;
    }
    if (UnrealNetAssets::Exists(Package) || !FPackageName::IsValidLongPackageName(Package))
    {
        Error = TEXT("Cannot create Blueprint at ") + Package;
        return nullptr;
    }
    UPackage* Outer = NewPackage(Package);
    const FName Name(*FPackageName::GetLongPackageAssetName(Package));
    UBlueprint* Asset = FKismetEditorUtilities::CreateBlueprint(Parent, Outer, Name, BPTYPE_Normal);
    if (!Asset || !Asset->GeneratedClass || Asset->Status == BS_Error || Asset->ParentClass != Parent ||
        Asset->GeneratedClass->GetSuperClass() != Parent || !IsValid(Asset->GeneratedClass->GetDefaultObject()))
    {
        Error = TEXT("Cannot compile Blueprint ") + Package;
        return nullptr;
    }
    Asset->SetFlags(RF_Public | RF_Standalone);
    return Asset;
}

FUnrealNetAssetWrites::~FUnrealNetAssetWrites()
{
    for (const auto& Entry : Originals)
    {
        if (!FFileHelper::SaveArrayToFile(Entry.Value, *Entry.Key))
            UE_LOG(LogTemp, Error, TEXT("Failed to recover generated Blueprint file %s"), *Entry.Key);
    }
    for (const FString& Path : NewFiles)
        IFileManager::Get().Delete(*Path);
    for (const auto& Package : CleanPackages)
        if (Package.IsValid())
            Package->SetDirtyFlag(false);
    for (auto& Finish : Completion)
        Finish(false);
    // Failed graph saves can leave referenced Blueprints and structs alive until the next GC.
    // Release only package names allocated by this transaction so a retry works immediately.
    for (const auto& Package : NewPackages)
    {
        if (!Package.IsValid())
            continue;
        Package->SetDirtyFlag(false);
        ForEachObjectWithOuter(Package.Get(), [](UObject* Object)
        {
            Object->ClearFlags(RF_Public | RF_Standalone);
            Object->SetFlags(RF_Transient);
        });
        Package->SetFlags(RF_Transient);
        UE::Object::RenameLeakedPackage(Package.Get());
    }
}

bool FUnrealNetAssetWrites::Prepare(UBlueprint* Blueprint, const FUnrealNetClassSpec& Spec, FString& Error)
{
    UPackage* Package = Blueprint->GetOutermost();
    if (Package->GetName() != UnrealNetAssets::ParentPath(Spec) || Package->IsDirty())
    {
        Error = TEXT("The generated parent was moved or edited. Restore it before compiling: ") + Package->GetName();
        return false;
    }
    const FString ChildPath = UnrealNetAssets::ChildPath(Spec);
    if (FPackageName::DoesPackageExist(ChildPath))
    {
        // Include the saved child in name collision checks even if its map is not currently open.
        const FString ObjectPath = ChildPath + TEXT(".") + FPackageName::GetLongPackageAssetName(ChildPath);
        const auto* Child = LoadObject<UBlueprint>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn);
        if (!Child || !Child->GeneratedClass || !Child->GeneratedClass->IsChildOf(Blueprint->GeneratedClass))
        {
            Error = TEXT("The saved child no longer inherits the managed Blueprint: ") + ChildPath;
            return false;
        }
    }
    CleanPackages.Add(Package);
    return true;
}

bool FUnrealNetAssetWrites::Snapshot(const FString& Path, FString& Error)
{
    auto& Files = IFileManager::Get();
    if (!Files.FileExists(*Path))
    {
        NewFiles.Add(Path);
        return true;
    }
    TArray<uint8> Bytes;
    if (Files.IsReadOnly(*Path) || !FFileHelper::LoadFileToArray(Bytes, *Path))
    {
        Error = TEXT("Cannot update generated file. Check out or unlock ") + Path;
        return false;
    }
    Originals.Add(Path, MoveTemp(Bytes));
    return true;
}

bool FUnrealNetAssetWrites::Save(UObject* Asset, const FUnrealNetClassSpec* Spec, FString& Error)
{
    UPackage* Package = Asset->GetOutermost();
    const FString File =
        FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
    const bool bNew = !FPaths::FileExists(File);
    if (!Spec && !bNew)
    {
        Error = TEXT("Cannot overwrite a user asset: ") + File;
        return false;
    }
    const FString Json = Spec ? UnrealNetAssets::DescriptionPath(*Spec) : FString();
    if (!Snapshot(File, Error) || (Spec && !Snapshot(Json, Error)))
        return false;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
    FSavePackageArgs Args;
    Args.TopLevelFlags = RF_Public | RF_Standalone;
    Package->FullyLoad();
    Asset->MarkPackageDirty();
    if (!UPackage::SavePackage(Package, Asset, *File, Args) ||
        (Spec &&
         !FFileHelper::SaveStringToFile(Spec->Description, *Json, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)))
    {
        Error = TEXT("Could not save asset or C# description for ") + File;
        return false;
    }
    if (bNew)
        NewAssets.Add(Asset);
    return true;
}

void FUnrealNetAssetWrites::Commit()
{
    for (auto& Finish : Completion)
        Finish(true);
    Completion.Reset();
    for (const auto& Asset : NewAssets)
        if (Asset.IsValid())
            FAssetRegistryModule::AssetCreated(Asset.Get());
    NewAssets.Reset();
    NewPackages.Reset();
    NewFiles.Reset();
    Originals.Reset();
    CleanPackages.Reset();
}
