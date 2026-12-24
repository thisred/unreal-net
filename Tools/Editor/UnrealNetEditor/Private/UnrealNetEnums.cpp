#include "UnrealNetEnums.h"

#include "Engine/UserDefinedEnum.h"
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

UUserDefinedEnum* CreateTemporary(const FString& AssetName, const FUnrealNetEnumSpec& Spec, const FString& Signature)
{
    auto* Enum = NewObject<UUserDefinedEnum>(GetTransientPackage(), FName(*AssetName), RF_Transient | RF_Transactional);
    // UUserDefinedEnum::Serialize and PostLoad renumber by index. The managed descriptor keeps the original bytes.
    TArray<TPair<FName, int64>> Names;
    for (const auto& Pair : Spec.Entries)
    {
        Names.Emplace(FName(*(AssetName + TEXT("::") + Pair.Key)), Names.Num());
        Enum->DisplayNameMap.Add(FName(*Pair.Key), FText::AsCultureInvariant(Pair.Key));
    }
#if UE_VERSION_OLDER_THAN(5, 8, 0)
    if (!Enum->SetEnums(Names, UEnum::ECppForm::Namespaced))
#else
    if (!Enum->SetEnums(Names, UEnum::ECppForm::Namespaced, UEnum::EUnderlyingType::uint8, EEnumFlags::None,
                        UEnum::EAddMaxKeyIfMissing::Yes))
#endif
        return nullptr;
    Stamp(Enum, Spec.Name, Signature);
    return Enum;
}

bool EnsureOne(const FUnrealNetEnumSpec& Spec, bool bPersistent, FUnrealNetAssetWrites& Writes, FString& Error)
{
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
        if (!Matches(Enum, Spec, Signature) || !Enum->GetPathName().Equals(Path, ESearchCase::CaseSensitive) ||
            (!bOnDisk && CreatedEnums.FindRef(AssetName).Get() != Enum))
        {
            Error = TEXT("Generated enum conflicts with the C# declaration: ") + Path;
            return false;
        }
        // The transaction may have removed a newly written file after a later parent failed to compile.
        return bOnDisk || !bPersistent || Writes.Save(Enum, nullptr, Error);
    }

    UObject* Temporary = FindObjectFast<UObject>(GetTransientPackage(), FName(*AssetName));
    Enum = Temporary ? Cast<UUserDefinedEnum>(Temporary) : CreateTemporary(AssetName, Spec, Signature);
    if (!Matches(Enum, Spec, Signature) || !Enum->HasAnyFlags(RF_Transient) ||
        !Enum->GetName().Equals(AssetName, ESearchCase::CaseSensitive))
    {
        Error = TEXT("Conflicting or invalid preview enum: ") + AssetName;
        return false;
    }
    CreatedEnums.FindOrAdd(AssetName).Reset(Enum);
    if (!bPersistent)
        return true;

    // Promote the same object so existing preview pins and the persisted Blueprint agree on enum identity.
    const FSoftObjectPath Previous(Enum);
    UPackage* Outer = CreatePackage(*Package);
    if (!Outer || !Enum->Rename(*AssetName, Outer, REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional))
    {
        Error = TEXT("Cannot create generated enum at ") + Path;
        return false;
    }
    Enum->ClearFlags(RF_Transient);
    Enum->SetFlags(RF_Public | RF_Standalone);
    UnrealNetStructs::RefreshPreviewReferences(Previous, Enum);
    Stamp(Enum, Spec.Name, Signature);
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
