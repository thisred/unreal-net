#include "UnrealNetDynamicActor.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "Engine/UserDefinedEnum.h"
#include "HAL/FileManager.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/StructureEditorUtils.h"
#include "KismetCompilerModule.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "OrbitBlueprintComponent.h"
#include "OrbitBlueprintObject.h"
#include "OrbitManagedActor.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UObject/ObjectRename.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UnrealNetClassSpec.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"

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
        const auto* ActorDefaults = Cast<AActor>(Defaults);
        const FUnrealNetClassSpec Declared = Saved.Declared();
        int32 NumVariables = Declared.Fields.Num();
        for (const auto& Method : Declared.Functions)
            NumVariables += Method.Kind == TEXT("Delegate");
        if (Asset->NewVariables.Num() == NumVariables && Saved.MatchesPropertyMetadata(*Asset) &&
            (!Saved.HasNetworking() || (ActorDefaults && ActorDefaults->GetIsReplicated())) &&
            (VisitOrbitBlueprintActor(Defaults, Matches) || Matches(Cast<UOrbitBlueprintComponent>(Defaults)) ||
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
    // A read-only description can abort a save after the .uasset was
    // snapshotted. Do not rewrite untouched packages still open in UE.
    for (const FString& Path : Written)
    {
        const auto* Previous = Originals.Find(Path);
        if (Previous ? !FFileHelper::SaveArrayToFile(*Previous, *Path) : !IFileManager::Get().Delete(*Path))
            UE_LOG(LogTemp, Error, TEXT("Failed to recover generated file %s"), *Path);
    }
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
    if (Written.Contains(Path))
        return true;
    auto& Files = IFileManager::Get();
    if (!Files.FileExists(*Path))
        return true;
    TArray<uint8> Bytes;
    if (Files.IsReadOnly(*Path) || !FFileHelper::LoadFileToArray(Bytes, *Path))
    {
        Error = TEXT("Cannot update generated file. Check out or unlock ") + Path;
        return false;
    }
    Originals.Add(Path, MoveTemp(Bytes));
    return true;
}

bool FUnrealNetAssetWrites::CanMigrate(const UUserDefinedStruct* Struct) const
{
    return Struct && Structures.ContainsByPredicate([Struct](const auto& Item) { return Item.Get() == Struct; });
}

bool FUnrealNetAssetWrites::PrepareType(UObject* Asset, FString& Error)
{
    UPackage* Package = Asset->GetOutermost();
    if (Package != GetTransientPackage() && !Package->HasAnyFlags(RF_Transient))
    {
        const FString File = FPackageName::LongPackageNameToFilename(
            Package->GetName(), FPackageName::GetAssetPackageExtension());
        if (Package->IsDirty() || !FPaths::FileExists(File))
        {
            Error = TEXT("Restore the edited or missing generated C# type before compiling: ") + File;
            return false;
        }
        CleanPackages.Add(Package);
    }
    return true;
}

bool FUnrealNetAssetWrites::PrepareEnum(UUserDefinedEnum* Enum, TFunction<void()> Restore, FString& Error)
{
    if (CanMigrate(Enum))
        return true;
    if (!PrepareType(Enum, Error))
        return false;
    Enums.Add(Enum, MoveTemp(Restore));
    return true;
}

bool FUnrealNetAssetWrites::PrepareStruct(UUserDefinedStruct* Struct, FString& Error)
{
    if (CanMigrate(Struct))
        return true;
    if (!PrepareType(Struct, Error))
        return false;
    Structures.Add(Struct);
    return true;
}

bool FUnrealNetAssetWrites::RebuildStruct(UUserDefinedStruct* Struct, FString& Error)
{
    // UE 5.9 sorts dependencies on SubCategoryObject, missing struct types
    // in a map's value pin. An outer map may compile before its value type.
    const bool bNestedMap = Structures.ContainsByPredicate([&](const auto& Item)
    {
        if (!Item.IsValid())
            return false;
        for (const auto& Var : FStructureEditorUtils::GetVarDesc(Item.Get()))
        {
            if (Var.ContainerType != EPinContainerType::Map)
                continue;
            const auto* Value = Cast<UUserDefinedStruct>(Var.PinValueType.TerminalSubCategoryObject.Get());
            if (Value != Struct && CanMigrate(Value))
                return true;
        }
        return false;
    });
    if (!bNestedMap)
    {
        FStructureEditorUtils::OnStructureChanged(Struct);
        if (Struct->Status == UDSS_UpToDate)
            return true;
        Error = TEXT("Cannot recompile C# struct: ") + Struct->GetPathName() + TEXT(" ") + Struct->ErrorMessage;
        return false;
    }

    // Buffer diagnostics for intermediate passes. Retry incomplete owners
    // in dependency order before any class defaults or instances are restored.
    auto& Compiler = FModuleManager::LoadModuleChecked<IKismetCompilerInterface>(KISMET_COMPILER_MODULENAME);
    TGuardValue<FStructureEditorUtils::EStructureEditorChangeInfo> Change(
        FStructureEditorUtils::FStructEditorManager::ActiveChange, FStructureEditorUtils::Unknown);
    auto Compile = [&](UUserDefinedStruct* Type)
    {
        FCompilerResultsLog Results;
        Results.bSilentMode = true;
        Type->Status = UDSS_Dirty;
        Compiler.CompileStructure(Type, Results);
        Type->MarkPackageDirty();
        Type->OnChanged();
        const bool bRetryOwner = Results.NumErrors && Structures.ContainsByPredicate(
            [Type](const auto& Item) { return Item.IsValid() && Item.Get() != Type && Item->Status == UDSS_Error; });
        if (Type->Status != UDSS_UpToDate || (Results.NumErrors && !bRetryOwner))
        {
            Error = TEXT("Cannot recompile C# struct: ") + Type->GetPathName();
            for (const auto& Message : Results.Messages)
                Error += TEXT("\n") + Message->ToText().ToString();
            return false;
        }
        return true;
    };
    if (!Compile(Struct))
        return false;
    for (const auto& Item : Structures)
        if (Item.IsValid() && Item->Status != UDSS_UpToDate && !Compile(Item.Get()))
            return false;
    return true;
}

void FUnrealNetAssetWrites::RollbackTypes()
{
    // Rebuild the old property graph before restoring Blueprint defaults and instances.
    for (auto& Pair : Enums)
        Pair.Value();
    Enums.Reset();
    // Restore every description before Kismet starts duplicating dependent layouts.
    // Rebuild leaves first, just like the forward pass. UE excludes STRUCT_REINST_
    // duplicates from later fixups, so an outer duplicate must never refer to an
    // inner type that is about to shrink back to its previous layout.
    TArray<UUserDefinedStruct*> Changed;
    for (auto& Restore : RestoreStructures)
        Changed.Add(Restore());
    RestoreStructures.Reset();
    for (UUserDefinedStruct* Struct : Changed)
    {
        FString Reason;
        if (!RebuildStruct(Struct, Reason))
            UE_LOG(LogTemp, Error, TEXT("C# struct recovery failed: %s"), *Reason);
    }
}

bool FUnrealNetAssetWrites::SaveStructs(FString& Error)
{
    for (const auto& Item : Structures)
    {
        UUserDefinedStruct* Struct = Item.Get();
        if (!Struct || Struct->Status != UDSS_UpToDate)
        {
            Error = TEXT("Could not rebuild dependent C# struct: ") + GetNameSafe(Struct);
            return false;
        }
        if (!Struct->GetOutermost()->HasAnyFlags(RF_Transient) && !Save(Struct, nullptr, Error))
            return false;
    }
    return true;
}

bool FUnrealNetAssetWrites::Save(UObject* Asset, const FUnrealNetClassSpec* Spec, FString& Error)
{
    UPackage* Package = Asset->GetOutermost();
    const FString File =
        FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
    const bool bNew = !FPaths::FileExists(File);
    if (!Spec && !bNew && !CanMigrate(Cast<UUserDefinedStruct>(Asset)) &&
        !CanMigrate(Cast<UUserDefinedEnum>(Asset)))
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
    Written.Add(File);
    bool bSaved = UPackage::SavePackage(Package, Asset, *File, Args);
    if (bSaved && Spec)
    {
        Written.Add(Json);
        bSaved = FFileHelper::SaveStringToFile(Spec->Description, *Json, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }
    if (!bSaved)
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
    Enums.Reset();
    RestoreStructures.Reset();
    for (auto& Finish : Completion)
        Finish(true);
    Completion.Reset();
    for (const auto& Asset : NewAssets)
        if (Asset.IsValid())
            FAssetRegistryModule::AssetCreated(Asset.Get());
    NewAssets.Reset();
    NewPackages.Reset();
    Written.Reset();
    Originals.Reset();
    CleanPackages.Reset();
}
