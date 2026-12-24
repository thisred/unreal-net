#include "UnrealNetEnums.h"

#include "Engine/UserDefinedEnum.h"
#include "Kismet2/EnumEditorUtils.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetDynamicActor.h"
#include "UnrealNetStructs.h"

namespace UnrealNetEnums
{
namespace
{
constexpr TCHAR SignatureKey[] = TEXT("UnrealNetEnumSignature");

// A transient enum can be needed by several Blueprints, even across compilation and GC before their pins exist.
TMap<FString, TStrongObjectPtr<UUserDefinedEnum>> CreatedEnums;

FString PackagePath(const FString& AssetName)
{
    return TEXT("/Game/UnrealNet/Generated/Enums/") + AssetName;
}

bool IsIdentifier(const FString& Name)
{
    if (Name.IsEmpty() || !FChar::IsAlpha(Name[0]))
        return false;
    for (TCHAR Ch : Name)
        if (!FChar::IsAlnum(Ch) && Ch != TEXT('_'))
            return false;
    return true;
}
} // namespace

bool Describe(const FUnrealNetEnumSpec& Spec, FString& Signature)
{
    if (!IsIdentifier(Spec.Name) || Spec.Name.Len() < 2 || Spec.Name[0] != TEXT('E') || Spec.Entries.IsEmpty() ||
        Spec.Entries.Num() > MAX_uint8 || Spec.Entries[0].Value != 0)
        return false;
    Signature = TEXT("v1/") + Spec.Name;
    TSet<FName> Names;
    int32 Previous = -1;
    for (const auto& Pair : Spec.Entries)
    {
        if (!IsIdentifier(Pair.Key) || Pair.Key.Len() + Spec.Name.Len() + 32 >= NAME_SIZE ||
            Pair.Key.Equals(TEXT("MAX"), ESearchCase::IgnoreCase) || Pair.Key.EndsWith(TEXT("_MAX")) ||
            Pair.Value == MAX_uint8 || Pair.Value <= Previous || Names.Contains(FName(*Pair.Key)))
            return false;
        Names.Add(FName(*Pair.Key));
        Previous = Pair.Value;
        Signature += FString::Printf(TEXT("/%s=%d"), *Pair.Key, Previous);
    }
    return true;
}

namespace
{
const FUnrealNetEnumSpec* Declaration(const FUnrealNetClassSpec& Owner, const FString& Name)
{
    return Owner.Enums.FindByPredicate([&Name](const auto& Enum)
    {
        return Enum.Name.Equals(Name, ESearchCase::CaseSensitive);
    });
}

void Stamp(UUserDefinedEnum* Enum, const FString& Name, const FString& Signature)
{
    Enum->SetMetaData(TEXT("BlueprintType"), TEXT("true"));
    Enum->SetMetaData(TEXT("DisplayName"), *Name);
    Enum->SetMetaData(SignatureKey, *Signature);
}

bool Matches(const UUserDefinedEnum* Enum, const FUnrealNetEnumSpec& Spec, const FString& Signature)
{
    if (!IsValid(Enum) || Enum->GetCppForm() != UEnum::ECppForm::Namespaced ||
        Enum->NumEnums() != Spec.Entries.Num() + 1 || Enum->GetValueByIndex(Spec.Entries.Num()) != Spec.Entries.Num() ||
        !Enum->GetMetaData(SignatureKey, INDEX_NONE, false).Equals(Signature, ESearchCase::CaseSensitive) ||
        !Enum->GetMetaData(TEXT("DisplayName")).Equals(Spec.Name, ESearchCase::CaseSensitive) ||
        !Enum->HasMetaData(TEXT("BlueprintType")))
        return false;
    for (int32 Index = 0; Index < Spec.Entries.Num(); ++Index)
    {
        const FString& Name = Spec.Entries[Index].Key;
        if (Enum->GetValueByIndex(Index) != Index ||
            !Enum->GetNameStringByIndex(Index).Equals(Name, ESearchCase::CaseSensitive) ||
            !Enum->GetAuthoredNameStringByIndex(Index).Equals(Name, ESearchCase::CaseSensitive) ||
            !Enum->GetDisplayNameTextByIndex(Index).ToString().Equals(Name, ESearchCase::CaseSensitive) ||
            Enum->HasMetaData(TEXT("Hidden"), Index) || Enum->HasMetaData(TEXT("Spacer"), Index))
            return false;
    }
    return true;
}

bool SetLayout(UUserDefinedEnum* Enum, const FUnrealNetEnumSpec& Spec, const FString& Signature,
               const TMap<FName, FText>* RestoreNames = nullptr)
{
    // All existing ordinals are stable. Refresh listeners without renumbering
    // values in unrelated assets or marking all their packages dirty.
    const bool bRefresh = Enum->NumEnums() > 0;
    if (bRefresh)
        FEnumEditorUtils::FEnumEditorManager::Get().PreChange(Enum, FEnumEditorUtils::Changed);
    if (RestoreNames)
        Enum->DisplayNameMap = *RestoreNames;
    // UUserDefinedEnum::Serialize and PostLoad renumber by index. The managed descriptor keeps the original bytes.
    const FString AssetName = Enum->GetName();
    TArray<TPair<FName, int64>> Names;
    for (const auto& Pair : Spec.Entries)
    {
        Names.Emplace(FName(*(AssetName + TEXT("::") + Pair.Key)), Names.Num());
        Enum->DisplayNameMap.FindOrAdd(FName(*Pair.Key), FText::AsCultureInvariant(Pair.Key));
    }
#if UE_VERSION_OLDER_THAN(5, 8, 0)
    const bool bUpdated = Enum->SetEnums(Names, UEnum::ECppForm::Namespaced);
#else
    const bool bUpdated = Enum->SetEnums(Names, UEnum::ECppForm::Namespaced, UEnum::EUnderlyingType::uint8,
                                         EEnumFlags::None, UEnum::EAddMaxKeyIfMissing::Yes);
#endif
    if (bUpdated)
        Stamp(Enum, Spec.Name, Signature);
    if (bRefresh)
        FEnumEditorUtils::FEnumEditorManager::Get().PostChange(Enum, FEnumEditorUtils::Changed);
    return bUpdated && Matches(Enum, Spec, Signature);
}

bool EnsureOne(const FUnrealNetEnumSpec& Spec, bool bPersistent, FUnrealNetAssetWrites& Writes, FString& Error)
{
    // UUserDefinedEnum::SetEnums requires fewer than 255 entries before its MAX sentinel.
    if (Spec.Entries.Num() >= MAX_uint8)
    {
        Error = TEXT("Use prepare for a native enum with more than 254 entries: ") + Spec.Name;
        return false;
    }
    FString Signature;
    if (!Describe(Spec, Signature))
    {
        Error = TEXT("Invalid C# enum description: ") + Spec.Name;
        return false;
    }
    const FString AssetName = TEXT("UE_") + Spec.Name;
    const FString Package = PackagePath(AssetName);
    const FString Path = Package + TEXT(".") + AssetName;
    const bool bOnDisk = FPackageName::DoesPackageExist(Package);
    UObject* Existing = FindObject<UObject>(nullptr, *Path);
    if (!Existing && bOnDisk)
        Existing = LoadObject<UUserDefinedEnum>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_NoRedirects);
    auto* Enum = Cast<UUserDefinedEnum>(Existing);
    if (Existing || bOnDisk || FindPackage(nullptr, *Package))
    {
        const bool bUpdate = !Matches(Enum, Spec, Signature);
        if (!IsValid(Enum) || !Enum->GetPathName().Equals(Path, ESearchCase::CaseSensitive) ||
            (!bOnDisk && CreatedEnums.FindRef(AssetName).Get() != Enum) ||
            (bUpdate && (!Writes.CanMigrate(Enum) || !SetLayout(Enum, Spec, Signature))))
        {
            Error = TEXT("Generated enum conflicts with the C# declaration: ") + Path;
            return false;
        }
        // A preview consumer can be encountered before the saved owner of a shared enum.
        if (bUpdate || (bPersistent && !bOnDisk))
            return Writes.Save(Enum, nullptr, Error);
        return true;
    }

    UObject* Temporary = FindObjectFast<UObject>(GetTransientPackage(), FName(*AssetName));
    Enum = Temporary ? Cast<UUserDefinedEnum>(Temporary) :
                       NewObject<UUserDefinedEnum>(GetTransientPackage(), FName(*AssetName), RF_Transient | RF_Transactional);
    if (!Temporary)
    {
        // A rejected candidate has no published layout. Release its name so
        // the next compile may use a different declaration without restarting.
        Writes.OnFinish([AssetName, Preview = TWeakObjectPtr<UUserDefinedEnum>(Enum)](bool bCommit)
        {
            if (bCommit || !Preview.IsValid())
                return;
            CreatedEnums.Remove(AssetName);
            if (Preview->GetOutermost() == GetTransientPackage())
                Preview->Rename(nullptr, GetTransientPackage(),
                                REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
        });
    }
    if (!IsValid(Enum) || !Enum->HasAnyFlags(RF_Transient) ||
        !Enum->GetName().Equals(AssetName, ESearchCase::CaseSensitive) ||
        (!Matches(Enum, Spec, Signature) &&
         ((Temporary && !Writes.CanMigrate(Enum)) || !SetLayout(Enum, Spec, Signature))))
    {
        Error = TEXT("Conflicting or invalid preview enum: ") + AssetName;
        return false;
    }
    CreatedEnums.FindOrAdd(AssetName).Reset(Enum);
    if (!bPersistent)
        return true;

    // Promote the same object so existing preview pins and the persisted Blueprint agree on enum identity.
    const FSoftObjectPath Previous(Enum);
    UPackage* Outer = Writes.NewPackage(Package);
    if (!Outer || !Enum->Rename(*AssetName, Outer, REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional))
    {
        Error = TEXT("Cannot create generated enum at ") + Path;
        return false;
    }
    Enum->ClearFlags(RF_Transient);
    Enum->SetFlags(RF_Public | RF_Standalone);
    UnrealNetStructs::RefreshPreviewReferences(Previous, Enum);
    Stamp(Enum, Spec.Name, Signature);
    Writes.OnFinish([AssetName, Name = Spec.Name, Enum](bool bCommit)
    {
        if (bCommit || CreatedEnums.FindRef(AssetName).Get() != Enum)
            return;
        // The same preview may be used by other, already active classes.
        const FSoftObjectPath Saved(Enum);
        const FString RestoredSignature = Enum->GetMetaData(SignatureKey, INDEX_NONE, false);
        if (!Enum->Rename(*AssetName, GetTransientPackage(),
                          REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional))
        {
            UE_LOG(LogTemp, Error, TEXT("Cannot restore C# preview enum: %s"), *AssetName);
            return;
        }
        Enum->ClearFlags(RF_Public | RF_Standalone);
        Enum->SetFlags(RF_Transient);
        Stamp(Enum, Name, RestoredSignature);
        UnrealNetStructs::RefreshPreviewReferences(Saved, Enum);
    });
    return Writes.Save(Enum, nullptr, Error);
}
} // namespace

UEnum* Find(const FString& Name)
{
    check(IsInGameThread());
    if (!IsIdentifier(Name) || Name.Len() + 32 >= NAME_SIZE)
        return nullptr;
    const FString AssetName = TEXT("UE_") + Name;
    const FString Path = PackagePath(AssetName) + TEXT(".") + AssetName;
    auto* Enum = FindObject<UUserDefinedEnum>(nullptr, *Path);
    if (!Enum)
        Enum = FindObjectFast<UUserDefinedEnum>(GetTransientPackage(), FName(*AssetName));
    return IsValid(Enum) && Enum->HasMetaData(SignatureKey) &&
                   Enum->GetName().Equals(AssetName, ESearchCase::CaseSensitive)
               ? Enum
               : nullptr;
}

bool ValidateChanges(const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next, FString& Error)
{
    for (const auto& Old : Previous.Enums)
    {
        const auto* Updated = Declaration(Next, Old.Name);
        FString Before, After;
        // The signature encodes each /Name=byte in UE ordinal order. Include
        // the separator so a changed last value (e.g. 7 -> 73) is not an append.
        if (Updated && Describe(Old, Before) && Describe(*Updated, After) &&
            (After.Equals(Before, ESearchCase::CaseSensitive) ||
             (Next.Schema != Previous.Schema && After.StartsWith(Before + TEXT("/"), ESearchCase::CaseSensitive))))
            continue;
        Error = TEXT("Only append higher values to a published C# enum. Keep existing names, order and values: ") + Old.Name;
        return false;
    }
    return true;
}

bool PrepareChanges(const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next,
                    FUnrealNetAssetWrites& Writes, FString& Error)
{
    for (const auto& Old : Previous.Enums)
    {
        const auto* Updated = Declaration(Next, Old.Name);
        if (!Updated || Old.Entries.Num() == Updated->Entries.Num())
            continue;
        auto* Enum = Cast<UUserDefinedEnum>(Find(Old.Name));
        FString Signature;
        if (!Describe(Old, Signature) || !Matches(Enum, Old, Signature))
        {
            Error = TEXT("Generated enum no longer matches the active C# declaration: ") + Old.Name;
            return false;
        }
        if (Writes.CanMigrate(Enum))
            continue;
        auto Restore = [Target = TStrongObjectPtr<UUserDefinedEnum>(Enum), Old, Signature, Labels = Enum->DisplayNameMap]()
        {
            if (!Matches(Target.Get(), Old, Signature) && !SetLayout(Target.Get(), Old, Signature, &Labels))
                UE_LOG(LogTemp, Error, TEXT("C# enum recovery failed: %s"), *Old.Name);
        };
        if (!Writes.PrepareEnum(Enum, MoveTemp(Restore), Error))
            return false;
    }
    return true;
}

bool Ensure(const FUnrealNetClassSpec& Spec, bool bPersistent, FUnrealNetAssetWrites& Writes, FString& Error)
{
    check(IsInGameThread());
    for (const FUnrealNetEnumSpec& Enum : Spec.Enums)
        if (!EnsureOne(Enum, bPersistent, Writes, Error))
            return false;
    return true;
}

void Reset()
{
    CreatedEnums.Empty();
}
} // namespace UnrealNetEnums
