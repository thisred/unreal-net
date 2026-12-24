#include "UnrealNetReflection.h"

#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "OrbitBlueprintComponent.h"
#include "OrbitBlueprintObject.h"
#include "OrbitBridge.h"
#include "OrbitManagedActor.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetContainers.h"
#include "UnrealNetDynamicActor.h"
#include "UnrealNetDynamicClass.h"
#include "UnrealNetEnums.h"
#include "UnrealNetStructs.h"
#include "UObject/UObjectHash.h"

UClass* FUnrealNetClassSpec::NativeRoot() const
{
    switch (Kind)
    {
    case EUnrealNetClassKind::ActorComponent:
        return UOrbitBlueprintComponent::StaticClass();
    case EUnrealNetClassKind::SceneComponent:
        return UOrbitBlueprintSceneComponent::StaticClass();
    case EUnrealNetClassKind::Object:
        return UOrbitBlueprintObject::StaticClass();
    default:
        return AOrbitBlueprintActor::StaticClass();
    }
}

UClass* FUnrealNetClassSpec::ParentClass() const
{
    if (ManagedParent.IsEmpty())
        return NativeRoot();
    // A compile replaces the generated UClass while keeping its Blueprint.
    return ParentBlueprint.IsValid() ? ParentBlueprint->GeneratedClass.Get() : nullptr;
}

FUnrealNetClassSpec FUnrealNetClassSpec::Declared() const
{
    FUnrealNetClassSpec Local = *this;
    Local.Fields.RemoveAt(0, InheritedFieldCount);
    Local.Functions.RemoveAt(0, InheritedFunctionCount);
    Local.InheritedFieldCount = Local.InheritedFunctionCount = 0;
    return Local;
}

FString FUnrealNetReflection::ManagedRoot()
{
    return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Binaries/UnrealNet/Win64/Managed"));
}

namespace
{
using FLayoutMap = TMap<FString, FUnrealNetClassSpec>;
using FClassMap = TMap<FString, TUniquePtr<FUnrealNetDynamicClass>>;
FLayoutMap NativeLayouts;
FLayoutMap ActiveLayouts;
FClassMap DynamicClasses;

bool ReadEnums(const FJsonObject& Actor, FUnrealNetClassSpec& Spec)
{
    if (!Actor.HasField(TEXT("enums")))
        return true;
    const TArray<TSharedPtr<FJsonValue>>* Enums = nullptr;
    if (!Actor.TryGetArrayField(TEXT("enums"), Enums))
        return false;
    TSet<FName> Names;
    for (const auto& Item : *Enums)
    {
        const TSharedPtr<FJsonObject>* Object = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
        auto& Enum = Spec.Enums.AddDefaulted_GetRef();
        if (!Item->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("name"), Enum.Name) ||
            Enum.Name.Len() >= NAME_SIZE - 128 || Names.Contains(FName(*Enum.Name)) ||
            !(*Object)->TryGetArrayField(TEXT("entries"), Entries) || Entries->IsEmpty() || Entries->Num() > MAX_uint8)
            return false;
        Names.Add(FName(*Enum.Name));
        for (const auto& Entry : *Entries)
        {
            FString Name;
            int32 Value;
            if (!Entry->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("name"), Name) ||
                Enum.Name.Len() + Name.Len() >= NAME_SIZE - 128 ||
                !(*Object)->TryGetNumberField(TEXT("value"), Value) || Value < 0 || Value >= MAX_uint8)
                return false;
            Enum.Entries.Emplace(Name, static_cast<uint8>(Value));
        }
    }
    return true;
}

bool ReadStructs(const FJsonObject& Actor, FUnrealNetClassSpec& Spec)
{
    if (!Actor.HasField(TEXT("structs")))
        return true;
    const TArray<TSharedPtr<FJsonValue>>* Structs = nullptr;
    if (!Actor.TryGetArrayField(TEXT("structs"), Structs))
        return false;
    TSet<FName> Names;
    for (const auto& Value : *Structs)
    {
        const TSharedPtr<FJsonObject>* Object = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Fields = nullptr;
        auto& Struct = Spec.Structs.AddDefaulted_GetRef();
        if (!Value->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("name"), Struct.Name) ||
            Struct.Name.Len() >= NAME_SIZE - 128 || Struct.Name == TEXT("FVector") || Struct.Name == TEXT("FString") ||
            Names.Contains(FName(*Struct.Name)) || !(*Object)->TryGetArrayField(TEXT("fields"), Fields) ||
            Fields->IsEmpty())
            return false;
        Names.Add(FName(*Struct.Name));
        for (const auto& Field : *Fields)
        {
            FString Name, Type;
            if (!Field->TryGetObject(Object) || !(*Object)->TryGetStringField(TEXT("name"), Name) ||
                Name.Len() >= NAME_SIZE - 128 || !(*Object)->TryGetStringField(TEXT("type"), Type))
                return false;
            Struct.Fields.Emplace(Name, Type);
        }
    }
    return true;
}

bool IsManagedType(const FString& Type, const FUnrealNetClassSpec& Spec, bool bFunction)
{
    UnrealNetContainers::FType Container;
    if (Container.Parse(Type))
        return Container.IsSupported(Spec, bFunction);
    return Spec.Structs.ContainsByPredicate([&Type](const auto& Struct)
                                            { return Struct.Name.Equals(Type, ESearchCase::CaseSensitive); }) ||
           Spec.Enums.ContainsByPredicate([&Type](const auto& Enum)
                                          { return Enum.Name.Equals(Type, ESearchCase::CaseSensitive); });
}

bool IsPropertyType(const FUnrealNetFieldSpec& Field, const FUnrealNetClassSpec& Spec)
{
    const FString& Type = Field.Kind;
    if (Type == TEXT("int32") || Type == TEXT("bool") || Type == TEXT("float"))
        return true;
    return Field.bLive && (Type == TEXT("TObjectPtr<AActor>") || Type == TEXT("TObjectPtr<UObject>") ||
                           Type == TEXT("FString") || Type == TEXT("FVector") || IsManagedType(Type, Spec, false));
}

bool IsFrameType(const FString& Type, const FUnrealNetClassSpec& Spec)
{
    return Type == TEXT("int32") || Type == TEXT("float") || Type == TEXT("bool") || Type == TEXT("FString") ||
           Type == TEXT("FVector") || Type == TEXT("AActor*") || Type == TEXT("UObject*") ||
           IsManagedType(Type, Spec, true);
}

bool ReadSignature(const FJsonObject& Method, FUnrealNetFunctionSpec& Entry, const FUnrealNetClassSpec& Spec)
{
    TSet<FName> Reserved = {NAME_None,    TEXT("ReturnValue"), TEXT("Self"),
                            TEXT("Then"), TEXT("Execute"),     TEXT("OutputDelegate")};
    if (!Method.HasField(TEXT("result")) && !Method.HasField(TEXT("parameters")))
    {
        FString Argument;
        if (!Method.TryGetStringField(TEXT("argument"), Argument) || Argument.Len() >= NAME_SIZE ||
            !Method.TryGetBoolField(TEXT("returnsInt"), Entry.bReturnsInt))
            return false;
        Entry.Argument = FName(*Argument);
        return Entry.Kind != TEXT("Delegate") && (Argument.IsEmpty() || !Reserved.Contains(Entry.Argument));
    }
    const TArray<TSharedPtr<FJsonValue>>* Parameters = nullptr;
    if (Method.HasField(TEXT("argument")) || Method.HasField(TEXT("returnsInt")) ||
        !Method.TryGetStringField(TEXT("result"), Entry.Result) ||
        (Entry.Result != TEXT("void") && !IsFrameType(Entry.Result, Spec)) ||
        !Method.TryGetArrayField(TEXT("parameters"), Parameters) || Parameters->Num() > 16)
        return false;
    const bool bDelegate = Entry.Kind == TEXT("Delegate");
    if (bDelegate && (Entry.Result != TEXT("void") || Parameters->Num() > 8))
        return false;
    for (const auto& Value : *Parameters)
    {
        const TSharedPtr<FJsonObject>* Param = nullptr;
        FString Name;
        auto& Pin = Entry.Parameters.AddDefaulted_GetRef();
        if (!Value->TryGetObject(Param) || !(*Param)->TryGetStringField(TEXT("name"), Name) ||
            Name.Len() >= NAME_SIZE || !(*Param)->TryGetStringField(TEXT("type"), Pin.Type) ||
            !IsFrameType(Pin.Type, Spec) || !(*Param)->TryGetStringField(TEXT("direction"), Pin.Direction) ||
            (Pin.Direction != TEXT("in") &&
             (bDelegate || (Pin.Direction != TEXT("ref") && Pin.Direction != TEXT("out")))))
            return false;
        Pin.Name = FName(*Name);
        if (Reserved.Contains(Pin.Name))
            return false;
        Reserved.Add(Pin.Name);
    }
    return true;
}

bool ReadFunctions(const FJsonObject& Actor, FUnrealNetClassSpec& Spec, TSet<FName>& Names, FString& Error)
{
    if (!Actor.HasField(TEXT("functions")))
        return true;
    const TArray<TSharedPtr<FJsonValue>>* Functions = nullptr;
    if (!Actor.TryGetArrayField(TEXT("functions"), Functions))
    {
        Error = TEXT("Invalid C# function list on ") + Spec.ManagedName;
        return false;
    }
    for (const auto& Value : *Functions)
    {
        const auto& Method = Value->AsObject();
        FUnrealNetFunctionSpec Entry;
        FString Name;
        if (!Method.IsValid() || !Method->TryGetStringField(TEXT("name"), Name) || Name.Len() >= NAME_SIZE ||
            !Method->TryGetStringField(TEXT("kind"), Entry.Kind) || !ReadSignature(*Method, Entry, Spec) ||
            (Entry.Kind != TEXT("Callable") && Entry.Kind != TEXT("Delegate") &&
             Entry.Kind != TEXT("BlueprintNativeEvent") && Entry.Kind != TEXT("BlueprintImplementableEvent")))
        {
            Error = TEXT("Unsupported C# function or pin on ") + Spec.ManagedName + TEXT(".") + Name;
            return false;
        }
        Entry.Name = FName(*Name);
        if (Entry.Name.IsNone() || Entry.Name == TEXT("ExecuteUbergraph") || Names.Contains(Entry.Name) ||
            Spec.NativeRoot()->FindPropertyByName(Entry.Name) ||
            Spec.NativeRoot()->FindFunctionByName(Entry.Name))
        {
            Error = FString::Printf(TEXT("Conflicting K2 function: %s.%s"), *Spec.ManagedName, *Name);
            return false;
        }
        Names.Add(Entry.Name);
        Spec.Functions.Add(MoveTemp(Entry));
    }
    return true;
}

bool ReadClassGroup(const FJsonObject& Data, const FString& Group, TSet<FName>& Names,
                    FLayoutMap& Layouts, FString& Error)
{
    const bool bActor = Group == TEXT("actors");
    if (!bActor && !Data.HasField(Group))
        return true;
    const TArray<TSharedPtr<FJsonValue>>* Classes = nullptr;
    if (!Data.TryGetArrayField(Group, Classes))
    {
        Error = TEXT("Invalid C# class list: ") + Group;
        return false;
    }
    for (const auto& Entry : *Classes)
    {
        const TSharedPtr<FJsonObject>& Item = Entry->AsObject();
        FUnrealNetClassSpec Spec;
        FString Hash;
        const TArray<TSharedPtr<FJsonValue>>* Fields = nullptr;
        if (!Item.IsValid() || !Item->TryGetStringField(TEXT("nativeName"), Spec.NativeName) ||
            !Item->TryGetStringField(TEXT("managedName"), Spec.ManagedName) || Spec.ManagedName.IsEmpty() ||
            (Item->HasField(TEXT("parent")) && (!Item->TryGetStringField(TEXT("parent"), Spec.ManagedParent) ||
                                                Spec.ManagedParent.IsEmpty())) ||
            (Item->HasField(TEXT("abstract")) && !Item->TryGetBoolField(TEXT("abstract"), Spec.bAbstract)) ||
            !Item->TryGetStringField(TEXT("schema"), Hash) || Hash.Len() != 16 ||
            !Item->TryGetArrayField(TEXT("fields"), Fields) || Spec.NativeName.Len() < 2 ||
            Spec.NativeName.Len() >= NAME_SIZE - 64 || Spec.NativeName[0] != (bActor ? 'A' : 'U') ||
            Names.Contains(FName(*Spec.NativeName.RightChop(1))) || Layouts.Contains(Spec.ManagedName))
        {
            Error = TEXT("Invalid or duplicate C# class description.");
            return false;
        }
        if (!bActor || Item->HasField(TEXT("kind")))
        {
            FString Kind;
            Item->TryGetStringField(TEXT("kind"), Kind);
            if (Group == TEXT("objects") && Kind == TEXT("Object"))
                Spec.Kind = EUnrealNetClassKind::Object;
            else if (Group == TEXT("components") && Kind == TEXT("ActorComponent"))
                Spec.Kind = EUnrealNetClassKind::ActorComponent;
            else if (Group == TEXT("components") && Kind == TEXT("SceneComponent"))
                Spec.Kind = EUnrealNetClassKind::SceneComponent;
            else
            {
                Error = TEXT("Invalid C# class kind on ") + Spec.ManagedName;
                return false;
            }
        }
        Names.Add(FName(*Spec.NativeName.RightChop(1)));
        Spec.Schema = FCString::Strtoui64(*Hash, nullptr, 16);
        if (!ReadEnums(*Item, Spec) || !ReadStructs(*Item, Spec))
        {
            Error = TEXT("Invalid C# enum or struct list on ") + Spec.ManagedName;
            return false;
        }
        if (!UnrealNetStructs::Validate(Spec, Error))
            return false;
        TSet<FName> FieldNames;
        for (const auto& Value : *Fields)
        {
            const TSharedPtr<FJsonObject>& Field = Value->AsObject();
            FUnrealNetFieldSpec Member;
            FString Name;
            if (!Field.IsValid() || !Field->TryGetStringField(TEXT("name"), Name) || Name.Len() >= NAME_SIZE ||
                !Field->TryGetStringField(TEXT("kind"), Member.Kind) ||
                !Field->TryGetStringField(TEXT("defaultValue"), Member.DefaultValue) ||
                !Field->TryGetBoolField(TEXT("live"), Member.bLive) || !IsPropertyType(Member, Spec))
            {
                Error = TEXT("Unsupported field on ") + Spec.ManagedName;
                return false;
            }
            Member.Name = FName(*Name);
            if (Member.Name.IsNone() || FieldNames.Contains(Member.Name) ||
                Spec.NativeRoot()->FindPropertyByName(Member.Name) ||
                Spec.NativeRoot()->FindFunctionByName(Member.Name))
            {
                Error = FString::Printf(TEXT("Conflicting field %s.%s"), *Spec.ManagedName, *Name);
                return false;
            }
            FieldNames.Add(Member.Name);
            Spec.Fields.Add(MoveTemp(Member));
        }
        if (!ReadFunctions(*Item, Spec, FieldNames, Error))
            return false;
        FString ClassJson;
        FJsonSerializer::Serialize(Item.ToSharedRef(), TJsonWriterFactory<>::Create(&ClassJson));
        Spec.Description = (bActor ? FString(TEXT("{\"actors\":[")) :
                            TEXT("{\"actors\":[],\"") + Group + TEXT("\":[")) + ClassJson + TEXT("]}");
        const FString Key = Spec.ManagedName;
        Layouts.Add(Key, MoveTemp(Spec));
    }
    return true;
}

template <typename T>
bool HasPrefix(const TArray<T>& Members, const TArray<T>& Base)
{
    if (Members.Num() < Base.Num())
        return false;
    for (int32 Index = 0; Index < Base.Num(); ++Index)
        if (Members[Index] != Base[Index])
            return false;
    return true;
}

bool LinkLayout(FUnrealNetClassSpec& Spec, const FLayoutMap& Parents, FString& Error)
{
    if (Spec.ManagedParent.IsEmpty())
    {
        Spec.Family = Spec.ManagedName;
        return true;
    }
    const auto* Parent = Parents.Find(Spec.ManagedParent);
    if (!Parent || Parent->Kind != Spec.Kind || !HasPrefix(Spec.Fields, Parent->Fields) ||
        !HasPrefix(Spec.Functions, Parent->Functions))
    {
        Error = TEXT("Mismatched C# class or inherited slots: ") + Spec.ManagedName + TEXT(" -> ") + Spec.ManagedParent;
        return false;
    }
    Spec.Family = Parent->Family;
    Spec.InheritedFieldCount = Parent->Fields.Num();
    Spec.InheritedFunctionCount = Parent->Functions.Num();
    return true;
}

// The exporter sorts by CLR name. Always construct, recompile and recover parents before children.
bool OrderLayouts(FLayoutMap& Layouts, FString& Error)
{
    TArray<FString> Queue;
    TMap<FString, TArray<FString>> Children;
    for (const auto& Pair : Layouts)
    {
        if (Pair.Value.ManagedParent.IsEmpty())
            Queue.Add(Pair.Key);
        else
            Children.FindOrAdd(Pair.Value.ManagedParent).Add(Pair.Key);
    }
    FLayoutMap Ordered;
    for (int32 Index = 0; Index < Queue.Num(); ++Index)
    {
        const FString Key = Queue[Index];
        auto& Spec = Layouts.FindChecked(Key);
        if (!LinkLayout(Spec, Ordered, Error))
            return false;
        Ordered.Add(Key, MoveTemp(Spec));
        if (auto* Derived = Children.Find(Key))
            Queue.Append(*Derived);
    }
    if (Ordered.Num() != Layouts.Num())
    {
        Error = TEXT("A C# base class is missing or the inheritance hierarchy contains a cycle.");
        return false;
    }
    Layouts = MoveTemp(Ordered);
    return true;
}

bool ReadLayouts(const FString& Path, FLayoutMap& Layouts, FString& Error, bool bSingleAsset = false)
{
    FString Source;
    TSharedPtr<FJsonObject> Data;
    if (!FFileHelper::LoadFileToString(Source, *Path) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Data) || !Data.IsValid())
    {
        Error = TEXT("Cannot load C# type descriptions. Run prepare again.");
        return false;
    }
    // UE strips the class prefix, so AWidget and UWidget also share a generated asset path.
    TSet<FName> Names;
    if (!ReadClassGroup(*Data, TEXT("actors"), Names, Layouts, Error) ||
        !ReadClassGroup(*Data, TEXT("components"), Names, Layouts, Error) ||
        !ReadClassGroup(*Data, TEXT("objects"), Names, Layouts, Error))
        return false;
    if (!bSingleAsset)
        return OrderLayouts(Layouts, Error);
    if (Layouts.Num() != 1)
    {
        Error = TEXT("Expected one C# class in generated Blueprint description: ") + Path;
        return false;
    }
    return true;
}

bool HasEditorInstances(UClass* Class, UWorld* World)
{
    if (Class->IsChildOf<AActor>())
        return World && TActorIterator<AActor>(World, Class);

    // A UObject can be owned by an asset instead of the current level. Never replace its live schema.
    TArray<UObject*> Instances;
    GetObjectsOfClass(Class, Instances, true, RF_ClassDefaultObject);
    if (Class->IsChildOf<UOrbitManagedObject>())
        return !Instances.IsEmpty();
    return Instances.ContainsByPredicate([World](const UObject* Component)
    {
        return Component->IsTemplate() || (World && Component->GetWorld() == World);
    });
}

bool ValidateChanges(const FLayoutMap& Proposed, FString& Error)
{
    for (const auto& Pair : ActiveLayouts)
    {
        if (!Proposed.Contains(Pair.Key))
        {
            Error = TEXT("Removing or renaming a C# class requires prepare: ") + Pair.Key;
            return false;
        }
        const auto& Next = Proposed.FindChecked(Pair.Key);
        if (Pair.Value.Kind != Next.Kind || Pair.Value.NativeName != Next.NativeName ||
            Pair.Value.ManagedParent != Next.ManagedParent || Pair.Value.bAbstract != Next.bAbstract)
        {
            Error = TEXT("Changing a C# class name, base or abstract flag requires prepare: ") + Pair.Key;
            return false;
        }
        for (const auto& Enum : Pair.Value.Enums)
        {
            if (!Next.Enums.Contains(Enum))
            {
                Error = TEXT("Cannot change a published C# enum. Introduce a new name: ") + Enum.Name;
                return false;
            }
        }
        for (const auto& Struct : Pair.Value.Structs)
        {
            if (!Next.Structs.Contains(Struct))
            {
                Error = TEXT("Cannot change a published C# struct. Introduce a new name: ") + Struct.Name;
                return false;
            }
        }
        for (const auto& Old : Pair.Value.Functions)
        {
            const auto* Method = Next.Functions.FindByPredicate([&Old](const FUnrealNetFunctionSpec& Entry)
                                                                { return Entry.Name == Old.Name; });
            if (!Method || Method->Kind != Old.Kind || Method->Argument != Old.Argument ||
                Method->bReturnsInt != Old.bReturnsInt || Method->Result != Old.Result ||
                Method->Parameters != Old.Parameters)
            {
                Error =
                    TEXT("Cannot remove or change pins of a live C# function. Add a new name and migrate callers: ") +
                    Pair.Key + TEXT(".") + Old.Name.ToString();
                return false;
            }
        }
    }
    for (const auto& Pair : Proposed)
    {
        const FUnrealNetClassSpec* Native = NativeLayouts.Find(Pair.Key);
        if (!Native)
        {
            if (FindFirstObject<UClass>(FStringView(Pair.Value.NativeName).RightChop(1), EFindFirstObjectOptions::NativeFirst))
            {
                Error = TEXT("A UE class already uses the name ") + Pair.Value.NativeName;
                return false;
            }
            continue;
        }
        if ((Native->Schema == Pair.Value.Schema && Native->Kind == Pair.Value.Kind) || !GEditor)
            continue;
        // A map may contain instances of the old cooked class. Never silently reinterpret those instances.
        const FString Path = TEXT("/Script/OrbitBridge.") + Native->NativeName.RightChop(1);
        UClass* Old = FindObject<UClass>(nullptr, *Path);
        UWorld* World = GEditor->GetEditorWorldContext().World();
        if (Old && HasEditorInstances(Old, World))
        {
            Error = TEXT("A level or Blueprint uses the native class. Run prepare to migrate: ") + Pair.Key;
            return false;
        }
    }
    return true;
}

bool LoadParents(const FLayoutMap& Proposed, FString& Error)
{
    for (const auto& Pair : Proposed)
    {
        const FString Json = UnrealNetAssets::DescriptionPath(Pair.Value);
        if (!FPaths::FileExists(Json))
            continue;
        FLayoutMap Saved;
        if (!ReadLayouts(Json, Saved, Error, true))
            return false;
        auto* Old = Saved.Find(Pair.Key);
        if (!Old || Old->NativeName != Pair.Value.NativeName || Old->Kind != Pair.Value.Kind ||
            Old->ManagedParent != Pair.Value.ManagedParent || Old->bAbstract != Pair.Value.bAbstract)
        {
            Error = TEXT("Conflicting generated C# description: ") + Json;
            return false;
        }
        if (!LinkLayout(*Old, ActiveLayouts, Error))
            return false;
        if (!Old->ManagedParent.IsEmpty())
        {
            const auto* Parent = DynamicClasses.Find(Old->ManagedParent);
            if (!Parent)
            {
                Error = TEXT("Missing saved C# ancestor: ") + Old->ManagedParent;
                return false;
            }
            Old->ParentBlueprint = (*Parent)->GetBlueprint();
        }
        UBlueprint* Asset = UnrealNetAssets::OpenParent(*Old, Error);
        if (!Asset)
            return false;
        auto Dynamic = MakeUnique<FUnrealNetDynamicClass>();
        Dynamic->Attach(Asset, *Old);
        DynamicClasses.Add(Pair.Key, MoveTemp(Dynamic));
        ActiveLayouts.Add(Pair.Key, *Old);
    }
    return true;
}

bool EnsureTypes(const FUnrealNetClassSpec& Spec, bool bPersistent, FUnrealNetAssetWrites& Writes, FString& Error)
{
    return UnrealNetEnums::Ensure(Spec, bPersistent, Writes, Error) &&
           UnrealNetStructs::Ensure(Spec, bPersistent, Writes, Error);
}

bool ApplyLayouts(FLayoutMap& Proposed, TSet<FString>& Created, FUnrealNetAssetWrites& Writes, FString& Error)
{
    // A new child can extend a class from the last native build. Materialize its whole family
    // together so the editor's base-class queries see siblings as well as the new descendant.
    TSet<FString> Families;
    for (const auto& Pair : Proposed)
    {
        const auto* Native = NativeLayouts.Find(Pair.Key);
        if (!Native || Native->Schema != Pair.Value.Schema || DynamicClasses.Contains(Pair.Key))
            Families.Add(Pair.Value.Family);
    }
    // Load saved children and check dirty packages before Kismet can reinstance any descendant.
    TSet<FString> Changed;
    for (const auto& Pair : Proposed)
    {
        if (!Families.Contains(Pair.Value.Family))
            continue;
        const auto* Previous = ActiveLayouts.Find(Pair.Key);
        const auto* Current = DynamicClasses.Find(Pair.Key);
        if (Current && Previous && Previous->Schema == Pair.Value.Schema && !Changed.Contains(Pair.Value.ManagedParent))
        {
            if (!EnsureTypes(Pair.Value, false, Writes, Error))
                return false;
            continue;
        }
        Changed.Add(Pair.Key);
        UBlueprint* Asset = Current ? (*Current)->GetBlueprint() : nullptr;
        if (Asset && Asset->GetOutermost() != GetTransientPackage() && !Writes.Prepare(Asset, Pair.Value, Error))
            return false;
    }
    for (auto& Pair : Proposed)
    {
        auto& Spec = Pair.Value;
        if (!Families.Contains(Spec.Family))
            continue;
        if (!Spec.ManagedParent.IsEmpty())
            Spec.ParentBlueprint = DynamicClasses.FindChecked(Spec.ManagedParent)->GetBlueprint();
        if (!Changed.Contains(Pair.Key))
            continue;
        auto& Dynamic = DynamicClasses.FindOrAdd(Pair.Key);
        if (!Dynamic)
        {
            Created.Add(Pair.Key);
            Dynamic = MakeUnique<FUnrealNetDynamicClass>();
        }
        UBlueprint* Asset = Dynamic->GetBlueprint();
        const bool bPersistent = Asset && Asset->GetOutermost() != GetTransientPackage();
        if (!EnsureTypes(Spec, bPersistent, Writes, Error) || !Dynamic->Update(Spec, Error))
            return false;
    }
    for (const auto& Pair : Proposed)
    {
        if (!Changed.Contains(Pair.Key))
            continue;
        UBlueprint* Asset = DynamicClasses.FindChecked(Pair.Key)->GetBlueprint();
        if (Asset->GetOutermost() != GetTransientPackage() && !Writes.Save(Asset, &Pair.Value, Error))
            return false;
    }
    return true;
}

void CommitLayouts(FLayoutMap&& Proposed)
{
    for (auto& Pair : DynamicClasses)
        Pair.Value->Commit();
    ActiveLayouts = MoveTemp(Proposed);
}

void RestoreLayouts(const TSet<FString>& Created)
{
    for (const auto& Key : Created)
        DynamicClasses.Remove(Key);
    for (const auto& Pair : ActiveLayouts)
    {
        if (auto* Dynamic = DynamicClasses.Find(Pair.Key))
        {
            FString Error;
            if (!(*Dynamic)->Rollback(Error))
            {
                UE_LOG(LogTemp, Error, TEXT("C# layout recovery failed: %s"), *Error);
            }
        }
    }
}
} // namespace

void FUnrealNetReflection::Initialize()
{
    FOrbitBridge::EditorActorResolver().BindStatic(&FUnrealNetReflection::Find);
    FOrbitBridge::EditorComponentResolver().BindStatic(&FUnrealNetReflection::Find);
    FOrbitBridge::EditorObjectResolver().BindStatic(&FUnrealNetReflection::Find);
    if (!FPaths::FileExists(ManagedRoot() / TEXT("NativeTypes.json")))
        return;
    FString Error;
    if (!ReadLayouts(ManagedRoot() / TEXT("NativeTypes.json"), NativeLayouts, Error))
    {
        UE_LOG(LogTemp, Error, TEXT("%s"), *Error);
        return;
    }
    ActiveLayouts = NativeLayouts;
    FLayoutMap Saved;
    TSet<FString> Created;
    FUnrealNetAssetWrites Writes;
    if (ReadLayouts(ManagedRoot() / TEXT("EditorTypes.json"), Saved, Error) && LoadParents(Saved, Error) &&
        ValidateChanges(Saved, Error) && ApplyLayouts(Saved, Created, Writes, Error))
    {
        Writes.Commit();
        CommitLayouts(MoveTemp(Saved));
        return;
    }
    RestoreLayouts(Created);
    DynamicClasses.Empty();
    ActiveLayouts = NativeLayouts;
    UE_LOG(LogTemp, Error, TEXT("C# editor layout initialization failed: %s"), *Error);
}

void FUnrealNetReflection::Shutdown()
{
    FOrbitBridge::EditorActorResolver().Unbind();
    FOrbitBridge::EditorComponentResolver().Unbind();
    FOrbitBridge::EditorObjectResolver().Unbind();
    DynamicClasses.Empty();
    UnrealNetEnums::Reset();
    UnrealNetStructs::Reset();
    ActiveLayouts.Empty();
    NativeLayouts.Empty();
}

UClass* FUnrealNetReflection::Find(const FString& ManagedName)
{
    const auto* Dynamic = DynamicClasses.Find(ManagedName);
    return Dynamic ? (*Dynamic)->GetClass() : nullptr;
}

bool FUnrealNetReflection::Publish(const FString& Candidate, FString& Error)
{
    check(IsInGameThread());
    const FString Root = ManagedRoot();
    const FString Stage = Root / TEXT("Stage") / Candidate;
    const FString Types = TEXT("EditorTypes.json");
    const FString DLL = TEXT("Orbit.Game.dll");
    const FString Catalog = TEXT("Orbit.Features.json");
    FLayoutMap Proposed;
    if (!ReadLayouts(Stage / Types, Proposed, Error) || !ValidateChanges(Proposed, Error))
        return false;
    auto& Files = IFileManager::Get();
    const bool bFeatures = Files.FileExists(*(Stage / Catalog));
    if (bFeatures && Files.Copy(*(Stage / TEXT("PreviousFeatures.json")), *(Root / Catalog)) != COPY_OK)
    {
        Error = TEXT("Could not back up the gameplay catalog. Run prepare again.");
        return false;
    }
    if (!Files.FileExists(*(Stage / DLL)) || Files.Copy(*(Stage / TEXT("Previous.json")), *(Root / Types)) != COPY_OK)
    {
        Error = TEXT("Incomplete C# candidate. Run prepare again.");
        return false;
    }
    TSet<FString> Created;
    FUnrealNetAssetWrites Writes;
    if (!ApplyLayouts(Proposed, Created, Writes, Error))
    {
        RestoreLayouts(Created);
        return false;
    }
    // Each catalog references a complete, immutable build. Publish its pointer alongside the lobby.
    if ((bFeatures && !Files.Move(*(Root / Catalog), *(Stage / Catalog), true)) ||
        !Files.Move(*(Root / Types), *(Stage / Types), true) ||
        !Files.Move(*(Root / DLL), *(Stage / DLL), true))
    {
        if (bFeatures) Files.Move(*(Root / Catalog), *(Stage / TEXT("PreviousFeatures.json")), true);
        Files.Move(*(Root / Types), *(Stage / TEXT("Previous.json")), true);
        RestoreLayouts(Created);
        Error = TEXT("Could not activate the C# module. Check write access.");
        return false;
    }
    Writes.Commit();
    CommitLayouts(MoveTemp(Proposed));
    Files.Delete(*(Stage / TEXT("Previous.json")));
    if (bFeatures) Files.Delete(*(Stage / TEXT("PreviousFeatures.json")));
    Files.DeleteDirectory(*Stage, false, false);
    return true;
}

UClass* FUnrealNetReflection::Persist(const FString& ClassName, FString& Error)
{
    check(IsInGameThread());
    if (!GEditor || GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
    {
        Error = TEXT("Stop PIE before creating a C# Blueprint.");
        return nullptr;
    }
    const FUnrealNetClassSpec* Target = nullptr;
    for (const auto& Pair : ActiveLayouts)
        if (Pair.Value.NativeName == ClassName)
        {
            Target = &Pair.Value;
            break;
        }
    if (!Target)
    {
        Error = TEXT("请先编译 C# Actor、组件或 UObject，并输入完整类名，例如 AMyPickup 或 UMyItem。");
        return nullptr;
    }
    if (Target->bAbstract)
    {
        Error = TEXT("Select a concrete C# class. Its abstract ancestors are saved automatically.");
        return nullptr;
    }
    const FString ChildPath = UnrealNetAssets::ChildPath(*Target);
    if (UnrealNetAssets::Exists(ChildPath))
    {
        Error = TEXT("A Blueprint already exists. No files were replaced: ") + ChildPath;
        return nullptr;
    }
    TSet<FString> Ancestors;
    for (auto* Type = Target; Type; Type = ActiveLayouts.Find(Type->ManagedParent))
        Ancestors.Add(Type->ManagedName);

    // Saving the leaf also requires persistent parent packages. Rebuild transient siblings
    // under the new base without creating assets for them or replacing any user Blueprint.
    FUnrealNetAssetWrites Writes;
    FClassMap Replacements;
    UWorld* World = GEditor->GetEditorWorldContext().World();
    auto Resolve = [&Replacements](const FString& Name) -> FUnrealNetDynamicClass*
    {
        if (auto* Replacement = Replacements.Find(Name))
            return Replacement->Get();
        const auto* Current = DynamicClasses.Find(Name);
        return Current ? Current->Get() : nullptr;
    };
    for (const auto& Pair : ActiveLayouts)
    {
        const auto& Spec = Pair.Value;
        const bool bSave = Ancestors.Contains(Pair.Key);
        if (!bSave && !Replacements.Contains(Spec.ManagedParent))
            continue;
        UClass* Old = Find(Pair.Key);
        if (Old && Old->GetOutermost() != GetTransientPackage())
            continue;
        if (Old && HasEditorInstances(Old, World))
        {
            Error = TEXT("请先移除该继承链中的临时预览实例，再创建持久化蓝图。");
            return nullptr;
        }
        if (bSave && (UnrealNetAssets::Exists(UnrealNetAssets::ParentPath(Spec)) ||
                      FPaths::FileExists(UnrealNetAssets::DescriptionPath(Spec))))
        {
            Error = TEXT("A generated C# asset already exists for ") + Spec.ManagedName;
            return nullptr;
        }
        // Preflight all target paths and preview instances before creating the first package.
        Replacements.Add(Pair.Key, MakeUnique<FUnrealNetDynamicClass>());
    }
    for (const auto& Pair : ActiveLayouts)
    {
        if (!Replacements.Contains(Pair.Key))
            continue;
        auto Spec = Pair.Value;
        auto* Dynamic = Resolve(Pair.Key);
        if (!Spec.ManagedParent.IsEmpty())
            Spec.ParentBlueprint = Resolve(Spec.ManagedParent)->GetBlueprint();
        const bool bSave = Ancestors.Contains(Pair.Key);
        if (!EnsureTypes(Spec, bSave, Writes, Error))
            return nullptr;
        if (bSave)
        {
            UBlueprint* Asset = UnrealNetAssets::Create(UnrealNetAssets::ParentPath(Spec), Spec.ParentClass(), Error);
            if (!Asset)
                return nullptr;
            Dynamic->Attach(Asset, {});
        }
        if (!Dynamic->Update(Spec, Error) || (bSave && !Writes.Save(Dynamic->GetBlueprint(), &Spec, Error)))
            return nullptr;
    }
    UBlueprint* Child = UnrealNetAssets::Create(ChildPath, Resolve(Target->ManagedName)->GetClass(), Error);
    if (!Child || !Writes.Save(Child, nullptr, Error))
        return nullptr;
    Writes.Commit();
    for (auto& Pair : Replacements)
    {
        Pair.Value->Commit();
        DynamicClasses.Add(Pair.Key, MoveTemp(Pair.Value));
    }
    return Child->GeneratedClass.Get();
}

bool FUnrealNetReflection::Preview(const FString& ActorName, FString& Error)
{
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!World || GEditor->IsPlaySessionInProgress())
    {
        Error = TEXT("Stop PIE and open an editor level first.");
        return false;
    }
    if (World->IsPartitionedWorld())
    {
        Error = TEXT("Transient C# previews need a non-partitioned level for PIE.");
        return false;
    }
    for (const auto& Pair : ActiveLayouts)
    {
        if (Pair.Value.Kind != EUnrealNetClassKind::Actor || Pair.Value.bAbstract || Pair.Value.NativeName != ActorName)
            continue;
        UClass* Class = Find(Pair.Key);
        if (!Class)
            break;
        FActorSpawnParameters Params;
        Params.ObjectFlags = RF_Transient | RF_NonPIEDuplicateTransient | RF_Transactional;
        Params.bCreateActorPackage = false;
        AActor* Actor = World->SpawnActor<AActor>(Class, FVector::ZeroVector, FRotator::ZeroRotator, Params);
        if (!Actor)
            break;
        Actor->SetActorLabel(ActorName + TEXT(" (C# Preview)"));
        GEditor->SelectNone(false, true);
        GEditor->SelectActor(Actor, true, true);
        return true;
    }
    Error = TEXT("Enter the full C# class name of a dynamic Actor, e.g. AMyPickup.");
    return false;
}
