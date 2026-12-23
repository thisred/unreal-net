#include "UnrealNetStructs.h"

#include "Kismet2/StructureEditorUtils.h"
#include "Misc/PackageName.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetDynamicActor.h"
#include "UnrealNetFrameGraphs.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"

namespace UnrealNetStructs
{
namespace
{
constexpr TCHAR SignatureKey[] = TEXT("UnrealNetStructSignature");
TMap<FString, TStrongObjectPtr<UUserDefinedStruct>> CreatedStructs;

FString PackagePath(const FString& AssetName)
{
    return TEXT("/Game/UnrealNet/Generated/Structs/") + AssetName;
}

bool IsIdentifier(const FString& Name)
{
    if (Name.IsEmpty() || Name.Len() + 64 >= NAME_SIZE || !FChar::IsAlpha(Name[0]))
        return false;
    for (TCHAR Ch : Name)
        if (!FChar::IsAlnum(Ch) && Ch != TEXT('_'))
            return false;
    return true;
}

bool Describe(const FUnrealNetStructSpec& Spec, FString& Signature)
{
    if (!IsIdentifier(Spec.Name) || Spec.Name.Len() < 2 || Spec.Name[0] != TEXT('F') || Spec.Fields.IsEmpty())
        return false;
    Signature = TEXT("UnrealNet/Struct/v1/") + Spec.Name;
    TSet<FName> Names;
    FString Previous;
    for (const auto& Field : Spec.Fields)
    {
        const FString& Type = Field.Value;
        if (!IsIdentifier(Field.Key) || Names.Contains(FName(*Field.Key)) ||
            Previous.Compare(Field.Key, ESearchCase::CaseSensitive) >= 0 ||
            (Type != TEXT("int32") && Type != TEXT("float") && Type != TEXT("bool") && Type != TEXT("FVector") &&
             Type != TEXT("FString") && Type != TEXT("TArray<int32>")))
            return false;
        Names.Add(FName(*Field.Key));
        Previous = Field.Key;
        Signature += TEXT("/") + Field.Key + TEXT("=") + Type;
    }
    return true;
}

FGuid MemberId(const FUnrealNetStructSpec& Spec, int32 Index)
{
    const auto& Field = Spec.Fields[Index];
    return FGuid::NewDeterministicGuid(TEXT("UnrealNet/Member/v1/") + Spec.Name + TEXT("/") + Field.Key + TEXT("/") +
                                       Field.Value);
}

FString MemberName(const FString& Name, uint32 Index, const FGuid& Id)
{
    // Cooked UUserDefinedStruct::GetAuthoredNameForField strips these two suffixes without editor data.
    return FString::Printf(TEXT("%s_%u_%s"), *Name, Index, *Id.ToString(EGuidFormats::Digits));
}

void Stamp(UUserDefinedStruct* Struct, const FString& Name, const FString& Signature)
{
    Struct->SetMetaData(TEXT("BlueprintType"), TEXT("true"));
    Struct->SetMetaData(TEXT("DisplayName"), *Name);
    Struct->SetMetaData(SignatureKey, *Signature);
}

bool HasType(const FProperty* Property, const FString& Type)
{
    if (Type == TEXT("FVector"))
    {
        const auto* Vector = CastField<FStructProperty>(Property);
        return Vector && Vector->Struct == TBaseStructure<FVector>::Get();
    }
    if (Type == TEXT("TArray<int32>"))
    {
        const auto* Array = CastField<FArrayProperty>(Property);
        return Array && Array->Inner && Array->Inner->IsA<FIntProperty>();
    }
    return (Type == TEXT("int32") && Property->IsA<FIntProperty>()) ||
           (Type == TEXT("float") && Property->IsA<FFloatProperty>()) ||
           (Type == TEXT("bool") && Property->IsA<FBoolProperty>()) ||
           (Type == TEXT("FString") && Property->IsA<FStrProperty>());
}

bool Matches(const UUserDefinedStruct* Struct, const FUnrealNetStructSpec& Spec, const FString& Signature)
{
    if (!IsValid(Struct) || Struct->Status != UDSS_UpToDate || Struct->Guid != FGuid::NewDeterministicGuid(Signature) ||
        !Struct->GetMetaData(SignatureKey).Equals(Signature, ESearchCase::CaseSensitive) ||
        !Struct->GetMetaData(TEXT("DisplayName")).Equals(Spec.Name, ESearchCase::CaseSensitive) ||
        !Struct->HasMetaData(TEXT("BlueprintType")) || !Struct->GetDefaultInstance())
        return false;
    const auto* Data = Cast<UUserDefinedStructEditorData>(Struct->EditorData);
    if (!Data || Data->VariablesDescriptions.Num() != Spec.Fields.Num())
        return false;

    TFieldIterator<FProperty> It(Struct, EFieldIterationFlags::None);
    for (int32 Index = 0; Index < Spec.Fields.Num(); ++Index)
    {
        const auto& Field = Spec.Fields[Index];
        const auto& Var = Data->VariablesDescriptions[Index];
        const FGuid Id = MemberId(Spec, Index);
        FEdGraphPinType Pin;
        if (!It || !UnrealNetFrames::PinType(Field.Value, false, Pin) || Var.ToPinType() != Pin || Var.bInvalidMember ||
            Var.bDontEditOnInstance || Var.VarGuid != Id ||
            !Var.FriendlyName.Equals(Field.Key, ESearchCase::CaseSensitive) ||
            !Var.VarName.ToString().Equals(MemberName(Field.Key, Index, Id), ESearchCase::CaseSensitive) ||
            It->GetFName() != Var.VarName || It->ArrayDim != 1 || !HasType(*It, Field.Value) ||
            !It->HasAllPropertyFlags(CPF_Edit | CPF_BlueprintVisible) ||
            It->HasAnyPropertyFlags(CPF_BlueprintReadOnly | CPF_EditConst | CPF_DisableEditOnInstance | CPF_Transient))
            return false;
        ++It;
    }
    if (It)
        return false;
    // The managed contract has no member initializers. Reject changed defaults even if the layout still matches.
    FUserStructOnScopeIgnoreDefaults Defaults(Struct);
    return Struct->CompareScriptStruct(Struct->GetDefaultInstance(), Defaults.GetStructMemory(), PPF_None);
}

UUserDefinedStruct* CreateTemporary(const FString& AssetName, const FUnrealNetStructSpec& Spec,
                                    const FString& Signature)
{
    // Mirror FStructureEditorUtils::CreateUserDefinedStruct, but compile all member descriptions in one pass.
    auto* Struct =
        NewObject<UUserDefinedStruct>(GetTransientPackage(), FName(*AssetName), RF_Transient | RF_Transactional);
    auto* Data = NewObject<UUserDefinedStructEditorData>(Struct, NAME_None, RF_Transactional);
    Struct->EditorData = Data;
    Struct->Guid = FGuid::NewDeterministicGuid(Signature);
    Stamp(Struct, Spec.Name, Signature);
    Struct->Bind();
    Struct->StaticLink(true);
    Struct->Status = UDSS_Dirty;
    for (int32 Index = 0; Index < Spec.Fields.Num(); ++Index)
    {
        const auto& Field = Spec.Fields[Index];
        auto& Var = Data->VariablesDescriptions.AddDefaulted_GetRef();
        Var.VarGuid = MemberId(Spec, Index);
        Var.FriendlyName = Field.Key;
        Var.VarName = FName(*MemberName(Field.Key, Data->GenerateUniqueNameIdForMemberVariable(), Var.VarGuid));
        FEdGraphPinType Pin;
        if (!UnrealNetFrames::PinType(Field.Value, false, Pin) || !Var.SetPinType(Pin))
            return nullptr;
    }
    FStructureEditorUtils::CompileStructure(Struct);
    return Struct;
}

bool EnsureOne(const FUnrealNetStructSpec& Spec, bool bPersistent, FUnrealNetAssetWrites& Writes, FString& Error)
{
    FString Signature;
    if (!Describe(Spec, Signature))
    {
        Error = TEXT("Invalid C# struct description: ") + Spec.Name;
        return false;
    }
    const FString AssetName = TEXT("UE_") + Spec.Name;
    const FString Package = PackagePath(AssetName);
    const FString Path = Package + TEXT(".") + AssetName;
    const bool bOnDisk = FPackageName::DoesPackageExist(Package);
    UObject* Existing = FindObject<UObject>(nullptr, *Path);
    if (!Existing && bOnDisk)
        Existing = LoadObject<UUserDefinedStruct>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_NoRedirects);
    auto* Struct = Cast<UUserDefinedStruct>(Existing);
    if (Existing || bOnDisk || FindPackage(nullptr, *Package))
    {
        if (!Matches(Struct, Spec, Signature) || !Struct->GetPathName().Equals(Path, ESearchCase::CaseSensitive) ||
            (!bOnDisk && CreatedStructs.FindRef(AssetName).Get() != Struct))
        {
            Error = TEXT("Generated struct conflicts with the C# declaration: ") + Path;
            return false;
        }
        // A failed parent transaction can roll back the file while its generated struct is still loaded.
        return bOnDisk || !bPersistent || Writes.Save(Struct, nullptr, Error);
    }
    UObject* Temporary = FindObjectFast<UObject>(GetTransientPackage(), FName(*AssetName));
    Struct = Temporary ? Cast<UUserDefinedStruct>(Temporary) : CreateTemporary(AssetName, Spec, Signature);
    if (!Matches(Struct, Spec, Signature) || !Struct->HasAnyFlags(RF_Transient) ||
        !Struct->GetName().Equals(AssetName, ESearchCase::CaseSensitive))
    {
        Error = TEXT("Conflicting or invalid preview struct: ") + AssetName;
        return false;
    }
    CreatedStructs.FindOrAdd(AssetName).Reset(Struct);
    if (!bPersistent)
        return true;

    // Existing preview pins and the saved parent must reference the very same struct.
    UPackage* Outer = CreatePackage(*Package);
    if (!Outer || !Struct->Rename(*AssetName, Outer, REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional))
    {
        Error = TEXT("Cannot create generated struct at ") + Path;
        return false;
    }
    Struct->ClearFlags(RF_Transient);
    Struct->SetFlags(RF_Public | RF_Standalone);
    auto* Data = CastChecked<UUserDefinedStructEditorData>(Struct->EditorData);
    Data->ClearFlags(RF_Transient);
    Data->ReinitializeDefaultInstance();
    Stamp(Struct, Spec.Name, Signature);
    return Writes.Save(Struct, nullptr, Error);
}
} // namespace

FString ElementName(const FString& Type)
{
    return Type.StartsWith(TEXT("TArray<"), ESearchCase::CaseSensitive) && Type.EndsWith(TEXT(">"))
               ? Type.Mid(7, Type.Len() - 8)
               : Type;
}

UScriptStruct* Find(const FString& Name)
{
    check(IsInGameThread());
    if (!IsIdentifier(Name) || Name[0] != TEXT('F'))
        return nullptr;
    const FString AssetName = TEXT("UE_") + Name;
    const FString Path = PackagePath(AssetName) + TEXT(".") + AssetName;
    auto* Struct = FindObject<UUserDefinedStruct>(nullptr, *Path);
    if (!Struct)
        Struct = FindObjectFast<UUserDefinedStruct>(GetTransientPackage(), FName(*AssetName));
    return IsValid(Struct) && Struct->Status == UDSS_UpToDate && Struct->HasMetaData(SignatureKey) &&
                   Struct->GetName().Equals(AssetName, ESearchCase::CaseSensitive)
               ? Struct
               : nullptr;
}

bool Ensure(const FUnrealNetClassSpec& Spec, bool bPersistent, FUnrealNetAssetWrites& Writes, FString& Error)
{
    check(IsInGameThread());
    for (const FUnrealNetStructSpec& Struct : Spec.Structs)
        if (!EnsureOne(Struct, bPersistent, Writes, Error))
            return false;
    return true;
}

void Reset()
{
    CreatedStructs.Empty();
}
} // namespace UnrealNetStructs
