#include "UnrealNetStructs.h"

#include "GameFramework/Actor.h"
#include "Kismet2/StructureEditorUtils.h"
#include "Misc/PackageName.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetContainers.h"
#include "UnrealNetDynamicActor.h"
#include "UnrealNetEnums.h"
#include "UnrealNetFrameGraphs.h"
#include "UnrealNetReflection.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"

namespace UnrealNetStructs
{
namespace
{
constexpr TCHAR SignatureKey[] = TEXT("UnrealNetStructSignature");
constexpr TCHAR IdentityKey[] = TEXT("UnrealNetStructGuid");
TMap<FString, TStrongObjectPtr<UUserDefinedStruct>> CreatedStructs;

UPackage* PreviewPackage()
{
    // Kismet excludes structs in GetTransientPackage() from its search for
    // enclosing structs to recompile. Keep the package transient instead.
    static TWeakObjectPtr<UPackage> Package;
    if (!Package.IsValid())
    {
        Package = CreatePackage(TEXT("/Temp/UnrealNetStructs"));
        Package->SetFlags(RF_Transient);
    }
    return Package.Get();
}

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
    if (!IsIdentifier(Spec.Name) || Spec.Name.Len() < 2 || Spec.Name[0] != TEXT('F') || Spec.Fields.IsEmpty() ||
        Spec.Name == TEXT("FVector") || Spec.Name == TEXT("FString"))
        return false;
    Signature = TEXT("UnrealNet/Struct/v1/") + Spec.Name;
    TSet<FName> Names;
    FString Previous;
    for (const auto& Field : Spec.Fields)
    {
        const FString& Type = Field.Value;
        if (!IsIdentifier(Field.Key) || Names.Contains(FName(*Field.Key)) ||
            Previous.Compare(Field.Key, ESearchCase::CaseSensitive) >= 0)
            return false;
        Names.Add(FName(*Field.Key));
        Previous = Field.Key;
        Signature += TEXT("/") + Field.Key + TEXT("=") + Type;
    }
    return true;
}

bool BuildOrder(const FUnrealNetClassSpec& Spec, TArray<int32>& Order, TBitArray<>& HasClassPins, FString& Error)
{
    // Validate the entire graph before creating assets. The same struct may occur along paths of different depths.
    const int32 Count = Spec.Structs.Num();
    HasClassPins.Init(false, Count);
    TArray<int32> Remaining;
    TArray<int32> Depth;
    TArray<TArray<int32>> Users;
    Remaining.Init(0, Count);
    Depth.Init(1, Count);
    Users.SetNum(Count);
    for (int32 Index = 0; Index < Count; ++Index)
    {
        const auto& Struct = Spec.Structs[Index];
        FString Signature;
        if (!Describe(Struct, Signature))
        {
            Error = TEXT("Invalid C# struct description: ") + Struct.Name;
            return false;
        }
        for (const auto& Member : Struct.Fields)
        {
            const FString& Type = Member.Value;
            // A reference is not a by-value struct dependency. The referenced
            // class may itself declare a property of this struct type.
            UnrealNetContainers::FType Container;
            const bool bCollection = Container.Parse(Type);
            const FString& Element = !bCollection ? Type :
                (Container.Kind == EPinContainerType::Map ? Container.Value : Container.Element);
            if (Spec.References.Contains(FUnrealNetClassSpec::ReferenceName(Element, false)))
                HasClassPins[Index] = true;
            if (Type == TEXT("int32") || Type == TEXT("float") || Type == TEXT("bool") || Type == TEXT("FVector") ||
                Type == TEXT("FString") || Spec.IsReference(Type, false) ||
                Spec.Enums.ContainsByPredicate([&Type](const auto& Enum)
                                               { return Enum.Name.Equals(Type, ESearchCase::CaseSensitive); }))
                continue;
            int32 Inner = INDEX_NONE;
            if (bCollection)
            {
                if (!Container.IsSupported(Spec, false, &Inner))
                {
                    Error =
                        FString::Printf(TEXT("Unsupported collection %s in %s.%s"), *Type, *Struct.Name, *Member.Key);
                    return false;
                }
                if (Inner == INDEX_NONE)
                    continue;
            }
            else
                Inner = Spec.Structs.IndexOfByPredicate(
                    [&Type](const auto& Other) { return Other.Name.Equals(Type, ESearchCase::CaseSensitive); });
            if (Inner == INDEX_NONE)
            {
                Error = FString::Printf(TEXT("Unsupported type %s in %s.%s"), *Type, *Struct.Name, *Member.Key);
                return false;
            }
            Users[Inner].Add(Index);
            ++Remaining[Index];
        }
        if (!Remaining[Index])
            Order.Add(Index);
    }
    for (int32 Next = 0; Next < Order.Num(); ++Next)
    {
        const int32 Inner = Order[Next];
        for (int32 Outer : Users[Inner])
        {
            if (HasClassPins[Inner])
                HasClassPins[Outer] = true;
            Depth[Outer] = FMath::Max(Depth[Outer], Depth[Inner] + 1);
            if (Depth[Outer] > 16)
            {
                Error = TEXT("C# struct nesting exceeds 16 levels: ") + Spec.Structs[Outer].Name;
                return false;
            }
            if (--Remaining[Outer] == 0)
                Order.Add(Outer);
        }
    }
    if (Order.Num() != Count)
    {
        Error = TEXT("Circular C# struct dependency on ") + Spec.ManagedName;
        return false;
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
    // UE 5.9 rebuilds the package metadata from EditorData on every struct compile.
    // Also stamp the current package when a transient preview is promoted without recompiling.
    auto& Metadata = CastChecked<UUserDefinedStructEditorData>(Struct->EditorData)->MetaData;
    auto Set = [&](FName Key, const FString& Value)
    {
        Metadata.Add(Key, Value);
        Struct->SetMetaData(Key, *Value);
    };
    Set(TEXT("BlueprintType"), TEXT("true"));
    Set(TEXT("DisplayName"), Name);
    Set(SignatureKey, Signature);
    Set(IdentityKey, Struct->Guid.ToString());
}

bool MatchesMemberName(const FStructVariableDescription& Var)
{
    // The numeric suffix is allocated once. Sorting new fields ahead of an
    // existing one must not change the name serialized in maps and child BPs.
    FString Number = Var.VarName.ToString();
    if (!Number.RemoveFromStart(Var.FriendlyName + TEXT("_"), ESearchCase::CaseSensitive) ||
        !Number.RemoveFromEnd(TEXT("_") + Var.VarGuid.ToString(EGuidFormats::Digits), ESearchCase::CaseSensitive))
        return false;
    for (const TCHAR Ch : Number)
        if (!FChar::IsDigit(Ch))
            return false;
    return !Number.IsEmpty();
}

bool Matches(const UUserDefinedStruct* Struct, const FUnrealNetStructSpec& Spec, const FString& Signature)
{
    if (!IsValid(Struct) || Struct->Status != UDSS_UpToDate || !Struct->Guid.IsValid() ||
        (Struct->HasMetaData(IdentityKey) ? Struct->GetMetaData(IdentityKey) != Struct->Guid.ToString()
                                          : Struct->Guid != FGuid::NewDeterministicGuid(Signature)) ||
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
            !MatchesMemberName(Var) ||
            It->GetFName() != Var.VarName || !MatchesProperty(*It, Field.Value) ||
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

bool DescribeMembers(UUserDefinedStructEditorData* Data, const FUnrealNetStructSpec& Spec,
                     TArray<FStructVariableDescription>& Members)
{
    for (int32 Index = 0; Index < Spec.Fields.Num(); ++Index)
    {
        const auto& Field = Spec.Fields[Index];
        auto& Var = Members.AddDefaulted_GetRef();
        Var.VarGuid = MemberId(Spec, Index);
        Var.FriendlyName = Field.Key;
        const auto* Old = Data->VariablesDescriptions.FindByPredicate(
            [&Var](const auto& Item) { return Item.VarGuid == Var.VarGuid; });
        Var.VarName = Old ? Old->VarName :
            FName(*MemberName(Field.Key, Data->GenerateUniqueNameIdForMemberVariable(), Var.VarGuid));
        FEdGraphPinType Pin;
        if (!UnrealNetFrames::PinType(Field.Value, false, Pin) || !Var.SetPinType(Pin))
            return false;
    }
    return true;
}

bool Migrate(UUserDefinedStruct* Struct, const FUnrealNetStructSpec& Spec, const FString& Signature,
             FUnrealNetAssetWrites& Writes, FString& Error)
{
    if (!Writes.CanMigrate(Struct) || Struct->GetMetaData(SignatureKey) == Signature)
        return true;
    auto* Data = CastChecked<UUserDefinedStructEditorData>(Struct->EditorData);
    TArray<FStructVariableDescription> Members;
    if (!DescribeMembers(Data, Spec, Members))
    {
        Error = TEXT("Cannot resolve new C# struct fields: ") + Spec.Name;
        return false;
    }
    Writes.OnRestoreStruct([Struct, &Writes, Name = Spec.Name, Old = Struct->GetMetaData(SignatureKey),
                            Variables = MoveTemp(Data->VariablesDescriptions)]() mutable
    {
        CastChecked<UUserDefinedStructEditorData>(Struct->EditorData)->VariablesDescriptions = MoveTemp(Variables);
        Stamp(Struct, Name, Old);
        FString Reason;
        if (!Writes.RebuildStruct(Struct, Reason))
            UE_LOG(LogTemp, Error, TEXT("C# struct recovery failed: %s"), *Reason);
    });
    Data->VariablesDescriptions = MoveTemp(Members);
    Stamp(Struct, Spec.Name, Signature);
    // UE duplicates the old fields, relinks enclosing structs and reconstructs
    // Blueprint nodes. Keep the original struct GUID for unloaded assets.
    return Writes.RebuildStruct(Struct, Error);
}

UUserDefinedStruct* CreateStruct(UPackage* Outer, const FString& AssetName, const FUnrealNetStructSpec& Spec,
                                 const FString& Signature)
{
    // Mirror FStructureEditorUtils::CreateUserDefinedStruct, but compile all member descriptions in one pass.
    // UE 5.9 removes non-native RF_Transient struct variables when compiling
    // a Blueprint. Keep previews in the transient package without that flag.
    const EObjectFlags Flags = Outer->HasAnyFlags(RF_Transient) ? RF_NoFlags : (RF_Public | RF_Standalone);
    auto* Struct = NewObject<UUserDefinedStruct>(Outer, FName(*AssetName), Flags | RF_Transactional);
    auto* Data = NewObject<UUserDefinedStructEditorData>(Struct, NAME_None, RF_Transactional);
    Struct->EditorData = Data;
    Struct->Guid = FGuid::NewDeterministicGuid(Signature);
    Stamp(Struct, Spec.Name, Signature);
    Struct->Bind();
    Struct->StaticLink(true);
    Struct->Status = UDSS_Dirty;
    TArray<FStructVariableDescription> Members;
    if (!DescribeMembers(Data, Spec, Members))
    {
        Struct->Status = UDSS_Error;
        return Struct;
    }
    Data->VariablesDescriptions = MoveTemp(Members);
    FStructureEditorUtils::CompileStructure(Struct);
    return Struct;
}

bool EnsureOne(const FUnrealNetStructSpec& Spec, bool bPersistent, bool bHasClassPins,
               FUnrealNetAssetWrites& Writes, FString& Error)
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
        if (!Migrate(Struct, Spec, Signature, Writes, Error))
            return false;
        if (!Matches(Struct, Spec, Signature) || !Struct->GetPathName().Equals(Path, ESearchCase::CaseSensitive) ||
            (!bOnDisk && CreatedStructs.FindRef(AssetName).Get() != Struct))
        {
            Error = TEXT("Generated struct conflicts with the C# declaration: ") + Path;
            return false;
        }
        // A failed parent transaction can roll back the file while its generated struct is still loaded.
        return bOnDisk || !bPersistent || Writes.Save(Struct, nullptr, Error);
    }
    if (bPersistent && bHasClassPins)
    {
        // Promotion replaces transient UClasses with distinct CS_ classes. A
        // rename would preserve the old FObjectProperty and soft pin paths.
        // Compile a separate saved graph, keeping the preview intact until commit.
        Struct = CreateStruct(Writes.NewPackage(Package), AssetName, Spec, Signature);
        if (!Matches(Struct, Spec, Signature))
        {
            Error = TEXT("Cannot compile the saved C# struct: ") + Path;
            return false;
        }
        Writes.OnFinish([AssetName, Struct](bool bCommit)
        {
            if (bCommit)
                CreatedStructs.FindOrAdd(AssetName).Reset(Struct);
        });
        return Writes.Save(Struct, nullptr, Error);
    }
    UObject* Temporary = FindObjectFast<UObject>(PreviewPackage(), FName(*AssetName));
    Struct = Temporary ? Cast<UUserDefinedStruct>(Temporary) :
                         CreateStruct(PreviewPackage(), AssetName, Spec, Signature);
    if (!Temporary && bHasClassPins)
    {
        // A rejected candidate may discard all its class shells. Do not let a
        // retry bind to a preview whose properties still point at those classes.
        Writes.OnFinish([AssetName, Preview = TWeakObjectPtr<UUserDefinedStruct>(Struct)](bool bCommit)
        {
            if (!bCommit && Preview.IsValid())
            {
                CreatedStructs.Remove(AssetName);
                Preview->Rename(nullptr, GetTransientPackage(),
                                REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
            }
        });
    }
    if (!Migrate(Struct, Spec, Signature, Writes, Error))
        return false;
    if (!Matches(Struct, Spec, Signature) || Struct->GetOutermost() != PreviewPackage() ||
        !Struct->GetName().Equals(AssetName, ESearchCase::CaseSensitive))
    {
        Error = TEXT("Conflicting or invalid preview struct: ") + AssetName;
        return false;
    }
    CreatedStructs.FindOrAdd(AssetName).Reset(Struct);
    if (!bPersistent)
        return true;

    // Existing preview pins and the saved parent must reference the very same struct.
    const FSoftObjectPath Previous(Struct);
    UPackage* Outer = CreatePackage(*Package);
    if (!Outer || !Struct->Rename(*AssetName, Outer, REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional))
    {
        Error = TEXT("Cannot create generated struct at ") + Path;
        return false;
    }
    Struct->ClearFlags(RF_Transient);
    Struct->SetFlags(RF_Public | RF_Standalone);
    RefreshPreviewReferences(Previous, Struct);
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
        Struct = CreatedStructs.FindRef(AssetName).Get();
    return IsValid(Struct) && Struct->Status == UDSS_UpToDate && Struct->HasMetaData(SignatureKey) &&
                   Struct->GetName().Equals(AssetName, ESearchCase::CaseSensitive)
               ? Struct
               : nullptr;
}

bool Validate(const FUnrealNetClassSpec& Spec, FString& Error)
{
    TArray<int32> Order;
    TBitArray<> HasClassPins;
    return BuildOrder(Spec, Order, HasClassPins, Error);
}

bool PrepareChanges(const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next,
                    FUnrealNetAssetWrites& Writes, FString& Error)
{
    if (Previous.Structs.IsEmpty() || Previous.Structs == Next.Structs)
        return true;
    TArray<int32> Order;
    TBitArray<> HasClassPins;
    if (!BuildOrder(Previous, Order, HasClassPins, Error))
        return false;
    // Validate the old graph before Kismet touches any asset. Enclosing
    // structs recompile even if their own member list is unchanged.
    TSet<FString> Affected;
    for (int32 Index : Order)
    {
        const auto& Old = Previous.Structs[Index];
        const auto* New = Next.Structs.FindByPredicate([&Old](const auto& S) { return S.Name == Old.Name; });
        if (!New || (*New == Old && !Old.Fields.ContainsByPredicate([&Affected](const auto& Field)
        {
            UnrealNetContainers::FType Container;
            if (!Container.Parse(Field.Value))
                return Affected.Contains(Field.Value);
            return Affected.Contains(Container.Kind == EPinContainerType::Map ? Container.Value : Container.Element);
        })))
            continue;
        Affected.Add(Old.Name);
        auto* Struct = Cast<UUserDefinedStruct>(Find(Old.Name));
        FString Signature;
        if (!Describe(Old, Signature) || !Matches(Struct, Old, Signature))
        {
            Error = TEXT("Generated struct no longer matches the active C# declaration: ") + Old.Name;
            return false;
        }
        if (!Writes.PrepareStruct(Struct, Error))
            return false;
    }
    return true;
}

bool MatchesProperty(const FProperty* Property, const FString& Type)
{
    if (!Property || Property->ArrayDim != 1)
        return false;
    if (const auto* Struct = CastField<FStructProperty>(Property))
        return Struct->Struct && Struct->GetSize() == Struct->Struct->GetStructureSize() &&
               Struct->Struct == (Type == TEXT("FVector") ? TBaseStructure<FVector>::Get() : Find(Type));
    if (const auto* Byte = CastField<FByteProperty>(Property))
        return Byte->Enum && Byte->Enum == UnrealNetEnums::Find(Type);
    UnrealNetContainers::FType Container;
    if (Container.Parse(Type))
        return Container.Matches(Property);
    if (const auto* Object = CastField<FObjectProperty>(Property))
        return Object->PropertyClass && Object->PropertyClass == FUnrealNetReflection::ResolveReference(Type);
    return (Type == TEXT("int32") && Property->IsA<FIntProperty>()) ||
           (Type == TEXT("float") && Property->IsA<FFloatProperty>()) ||
           (Type == TEXT("bool") && Property->IsA<FBoolProperty>()) ||
           (Type == TEXT("FString") && Property->IsA<FStrProperty>());
}

void RefreshPreviewReferences(const FSoftObjectPath& Previous, UObject* Asset)
{
    // FStructVariableDescription stores a soft type path. Promoting an enum or nested struct leaves no redirector.
    for (const auto& Pair : CreatedStructs)
    {
        UUserDefinedStruct* Struct = Pair.Value.Get();
        if (!IsValid(Struct) || Struct->GetOutermost() != PreviewPackage())
            continue;
        auto* Data = CastChecked<UUserDefinedStructEditorData>(Struct->EditorData);
        for (auto& Var : Data->VariablesDescriptions)
            if (Var.SubCategoryObject.ToSoftObjectPath() == Previous)
                Var.SubCategoryObject = Asset;
    }
}

bool Ensure(const FUnrealNetClassSpec& Spec, bool bPersistent, FUnrealNetAssetWrites& Writes, FString& Error)
{
    check(IsInGameThread());
    TArray<int32> Order;
    TBitArray<> HasClassPins;
    if (!BuildOrder(Spec, Order, HasClassPins, Error))
        return false;
    for (int32 Index : Order)
        if (!EnsureOne(Spec.Structs[Index], bPersistent, HasClassPins[Index], Writes, Error))
            return false;
    return true;
}

void Reset()
{
    CreatedStructs.Empty();
}
} // namespace UnrealNetStructs
