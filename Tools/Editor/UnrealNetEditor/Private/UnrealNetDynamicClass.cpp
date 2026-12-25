#include "UnrealNetDynamicClass.h"
#include "UnrealNetDefaultComponents.h"
#include "UnrealNetFunctionGraphs.h"
#include "UnrealNetEnums.h"
#include "UnrealNetFrameGraphs.h"
#include "UnrealNetStructs.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Serialization/SerializedPropertyScope.h"
#include "Serialization/StructuredArchiveAdapters.h"

#include "ComponentTypeRegistry.h"
#include "EdGraphSchema_K2.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "OrbitBlueprintComponent.h"
#include "OrbitBlueprintObject.h"
#include "OrbitManagedActor.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetReflection.h"

// Class pickers are read by name through ReadActorClassProperty, never by
// index. Include them in Blueprint variable migration, but not in managed slots.
TArray<FUnrealNetFieldSpec> FUnrealNetClassSpec::DeclaredVariables() const
{
    TArray<FUnrealNetFieldSpec> Result;
    Result.Append(MakeArrayView(Fields).RightChop(InheritedFieldCount));
    for (const auto& Picker : MakeArrayView(ActorClasses).RightChop(InheritedActorClassCount))
    {
        auto& Field = Result.AddDefaulted_GetRef();
        Field.Name = Picker.Name;
        Field.Kind = TEXT("TSubclassOf<AActor>");
        Field.Category = TEXT("Orbit|") + NativeName;
    }
    return Result;
}

namespace
{
bool MatchesVariable(const FProperty* Property, const FString& Kind)
{
    if (!FUnrealNetClassSpec::WeakTarget(Kind).IsEmpty())
    {
        const auto* Weak = CastField<FWeakObjectProperty>(Property);
        return Weak && Weak->PropertyClass && Weak->PropertyClass == FUnrealNetReflection::ResolveWeakTarget(Kind);
    }
    if (FUnrealNetClassSpec::ClassConstraint(Kind).IsEmpty())
        return UnrealNetStructs::MatchesProperty(Property, Kind);
    return FUnrealNetReflection::MatchesClassConstraint(Property, Kind);
}

void HideGeneratedComponent(UClass* Class)
{
    // Kismet adds this metadata on every component Blueprint compile. Only a user's
    // persistent child belongs in Add Component, never the transient or generated parent.
    if (Class && Class->IsChildOf<UActorComponent>() &&
        Class->HasMetaData(FBlueprintMetadata::MD_BlueprintSpawnableComponent))
    {
        Class->RemoveMetaData(FBlueprintMetadata::MD_BlueprintSpawnableComponent);
        FComponentTypeRegistry::Get().Invalidate();
    }
}

bool IsScalar(const FString& Kind)
{
    return Kind == TEXT("int32") || Kind == TEXT("float") || Kind == TEXT("bool");
}

EPropertyFlags VariableFlags(const FUnrealNetFieldSpec& Field)
{
    EPropertyFlags Flags = CPF_Edit | CPF_BlueprintVisible;
    if (!Field.bLive || Field.bVisibleInstanceOnly || Field.bBlueprintReadOnly)
        Flags |= CPF_BlueprintReadOnly;
    if (Field.bVisibleInstanceOnly)
        Flags |= CPF_EditConst | CPF_DisableEditOnTemplate;
    if (Field.bReplicated)
        Flags |= CPF_Net;
    if (!Field.RepNotify.IsNone())
        Flags |= CPF_RepNotify;
    return Flags;
}

FBPVariableDescription DescribeVariable(const FUnrealNetFieldSpec& Field, const FBPVariableDescription* Previous)
{
    FBPVariableDescription Variable;
    Variable.VarName = Field.Name;
    Variable.FriendlyName = FName::NameToDisplayString(Field.Name.ToString(), Field.Kind == TEXT("bool"));
    Variable.Category = FText::FromString(Field.Category);
    Variable.PropertyFlags = VariableFlags(Field);
    Variable.RepNotifyFunc = Field.RepNotify;
    Variable.ReplicationCondition = Field.Condition;
    // Kismet recreates FProperties on compile. Store metadata on the Blueprint variable
    // itself and rebuild it from the declaration so removed keys cannot outlive an edit.
    const auto Set = [&Variable](FName Key, const FString& Value)
    {
        if (!Value.IsEmpty())
            Variable.SetMetaData(Key, Value);
    };
    Set(TEXT("EditCondition"), Field.EditCondition);
    Set(TEXT("ToolTip"), Field.ToolTip);
    Set(TEXT("ClampMin"), Field.ClampMin);
    Set(TEXT("ClampMax"), Field.ClampMax);
    if (!FUnrealNetClassSpec::WeakTarget(Field.Kind).IsEmpty())
    {
        if (UClass* Target = FUnrealNetReflection::ResolveWeakTarget(Field.Kind))
        {
            Variable.VarType.PinCategory = UEdGraphSchema_K2::PC_Object;
            Variable.VarType.PinSubCategoryObject = Target;
            Variable.VarType.bIsWeakPointer = true;
        }
    }
    else
        UnrealNetFrames::PinType(Field.Kind, false, Variable.VarType);
    Variable.VarGuid = Previous && Previous->VarType == Variable.VarType ? Previous->VarGuid : FGuid::NewGuid();
    if (IsScalar(Field.Kind))
        Variable.DefaultValue = Field.DefaultValue;
    return Variable;
}

// Use UE property tags inside structs. A UDS keeps its object identity across a
// recompile, but its old binary layout may no longer match the new fields.
struct FSnapshotArchive final : FObjectAndNameAsStringProxyArchive
{
    explicit FSnapshotArchive(FArchive& Inner) : FObjectAndNameAsStringProxyArchive(Inner, false)
    {
        SetWantBinaryPropertySerialization(false);
        ArNoDelta = true;
        ArNoIntraPropertyDelta = true;
    }

    using FObjectAndNameAsStringProxyArchive::operator<<;

    FArchive& operator<<(UObject*& Object) override
    {
        FString Path = IsSaving() && Object ? Object->GetPathName() : FString();
        InnerArchive << Path;
        if (IsLoading())
        {
            Object = Path.IsEmpty() ? nullptr : FSoftObjectPath(Path).ResolveObject();
            const auto* Ref = CastField<FObjectProperty>(InnerArchive.GetSerializedProperty());
            if (!Path.IsEmpty() && (!IsValid(Object) || (Ref && !Object->IsA(Ref->PropertyClass))))
                bReferencesValid = false;
        }
        return *this;
    }

    bool bReferencesValid = true;
};

struct FStoredField
{
    FName Kind;
    FEdGraphPinType Pin;
    TArray<uint8> Data;

    static bool Transfer(FArchive& Stream, FProperty* Field, UObject* Object)
    {
        FSnapshotArchive Archive(Stream);
        FSerializedPropertyScope Scope(Archive, Field);
        Field->SerializeItem(FStructuredArchiveFromArchive(Archive).GetSlot(),
                             Field->ContainerPtrToValuePtr<void>(Object));
        return Archive.bReferencesValid && !Archive.IsError() && !Stream.IsError();
    }

    bool Capture(FProperty* Field, UObject* Object)
    {
        FMemoryWriter Writer(Data);
        return GetDefault<UEdGraphSchema_K2>()->ConvertPropertyToPinType(Field, Pin) && Transfer(Writer, Field, Object);
    }

    bool Matches(FProperty* Field) const
    {
        FEdGraphPinType Current;
        return GetDefault<UEdGraphSchema_K2>()->ConvertPropertyToPinType(Field, Current) && Pin == Current;
    }

    bool Restore(FProperty* Field, UObject* Object) const
    {
        FMemoryReader Reader(Data);
        return Transfer(Reader, Field, Object) && Reader.Tell() == Data.Num();
    }
};
using FValues = TMap<FName, FStoredField>;
struct FInstanceValues
{
    FValues Managed;
    FValues ChildVariables;
    TOptional<UnrealNetDefaults::FActorOverrides> ActorOverrides;
    TOptional<UnrealNetDefaults::FPlayerOverrides> PlayerOverrides;
    bool bSyncReplication = false;
    TOptional<bool> ReplicationOverride;
};
using FPreviewState = TMap<FString, FInstanceValues>;

// Compiling an ancestor can reconstruct an instance from its CDO before a managed
// descendant can snapshot its own values. Preserve those variables by reflected type.
bool CaptureChildVariables(UClass* Parent, UObject* Object, FInstanceValues& Saved, FString& Error)
{
    for (UClass* Type = Object->GetClass(); Type && Type != Parent; Type = Type->GetSuperClass())
    {
        const auto* Blueprint = Cast<UBlueprint>(Type->ClassGeneratedBy);
        if (!Blueprint)
            continue;
        for (const FBPVariableDescription& Variable : Blueprint->NewVariables)
        {
            FProperty* Property = Type->FindPropertyByName(Variable.VarName);
            if (!Property || Property->GetOwnerClass() != Type ||
                Property->HasAnyPropertyFlags(CPF_Transient | CPF_InstancedReference | CPF_ContainsInstancedReference) ||
                !(Property->IsA<FNumericProperty>() || Property->IsA<FBoolProperty>() ||
                  Property->IsA<FNameProperty>() || Property->IsA<FStrProperty>() || Property->IsA<FEnumProperty>() ||
                  Property->IsA<FStructProperty>() || Property->IsA<FObjectProperty>() || Property->IsA<FWeakObjectProperty>() ||
                  Property->IsA<FArrayProperty>() || Property->IsA<FSetProperty>() || Property->IsA<FMapProperty>()))
                continue;
            if (!Saved.ChildVariables.Add(Variable.VarName).Capture(Property, Object))
            {
                Error = TEXT("Cannot snapshot child Blueprint variable ") + Variable.VarName.ToString();
                return false;
            }
        }
    }
    return true;
}

bool RestoreChildVariables(UClass* Parent, UObject* Object, const FInstanceValues& Saved, FString& Error)
{
    for (const auto& Entry : Saved.ChildVariables)
    {
        FProperty* Property = Object->GetClass()->FindPropertyByName(Entry.Key);
        // A descendant may still have its new layout while an ancestor rolls back.
        // Its own rollback will restore fields that were removed or retyped.
        if (!Property || !Property->GetOwnerClass()->IsChildOf(Parent) || Property->GetOwnerClass() == Parent ||
            !Entry.Value.Matches(Property))
            continue;
        if (!Entry.Value.Restore(Property, Object))
        {
            Error = TEXT("Cannot restore child Blueprint variable ") + Entry.Key.ToString();
            return false;
        }
    }
    return true;
}

// Parent defaults must be restored before evaluating child overrides, including on rollback.
TArray<UClass*> LoadedHierarchy(UClass* Root)
{
    TArray<UClass*> Types{Root};
    for (int32 Index = 0; Index < Types.Num(); ++Index)
    {
        TArray<UClass*> Children;
        GetDerivedClasses(Types[Index], Children, false);
        for (UClass* Child : Children)
        {
            if (!IsValid(Child) || Child->HasAnyClassFlags(CLASS_NewerVersionExists))
                continue;
            const auto* Asset = Cast<UBlueprint>(Child->ClassGeneratedBy);
            if (IsValid(Asset) && Asset->GeneratedClass.Get() == Child && Cast<UBlueprintGeneratedClass>(Child))
                Types.Add(Child);
        }
    }
    return Types;
}

bool ValidateDerivedNames(const TArray<UClass*>& Types, const FUnrealNetClassSpec& Spec, FString& Error)
{
    for (int32 Index = 1; Index < Types.Num(); ++Index)
    {
        const UClass* Type = Types[Index];
        const auto* Child = CastChecked<UBlueprint>(Type->ClassGeneratedBy);
        for (const auto& Part : Spec.Components)
        {
            const FProperty* Property = Type->FindPropertyByName(Part.Name);
            if ((Property && Property->GetOwnerClass() == Type) ||
                Type->FindFunctionByName(Part.Name, EIncludeSuperFlag::ExcludeSuper))
            {
                Error = TEXT("New component conflicts with derived Blueprint member ") + Child->GetPathName() +
                        TEXT(".") + Part.Name.ToString();
                return false;
            }
        }
        for (const FUnrealNetFunctionSpec& Method : Spec.Functions)
        {
            // Existing overrides are expected. A newly introduced member must not hide a child declaration.
            const bool bDelegate = Method.Kind == TEXT("Delegate");
            if (Types[0]->FindFunctionByName(Method.Name) || (bDelegate && Types[0]->FindPropertyByName(Method.Name)))
                continue;
            if (Type->FindPropertyByName(Method.Name) || Type->FindFunctionByName(Method.Name) ||
                (bDelegate && Type->FindFunctionByName(FName(*(Method.Name.ToString() + TEXT("__DelegateSignature"))))))
            {
                Error = TEXT("New C# function conflicts with derived Blueprint member ") + Child->GetPathName() +
                        TEXT(".") + Method.Name.ToString();
                return false;
            }
        }
        for (const FUnrealNetFieldSpec& Field : Spec.Fields)
        {
            const FProperty* Property = Type->FindPropertyByName(Field.Name);
            if ((Property && Property->GetOwnerClass() == Type) ||
                Type->FindFunctionByName(Field.Name, EIncludeSuperFlag::ExcludeSuper) ||
                Child->NewVariables.ContainsByPredicate([&Field](const FBPVariableDescription& Variable)
                                                        { return Variable.VarName == Field.Name; }))
            {
                Error = FString::Printf(TEXT("%s.%s conflicts with a member declared by derived Blueprint %s"),
                                        *Spec.NativeName, *Field.Name.ToString(), *Child->GetPathName());
                return false;
            }
        }
    }
    return true;
}

bool ValidateGeneratedVariables(const UBlueprint& Asset, const FUnrealNetClassSpec& Previous, FString& Error)
{
    for (const FBPVariableDescription& Variable : Asset.NewVariables)
    {
        if (Variable.VarType.PinCategory == UEdGraphSchema_K2::PC_MCDelegate &&
            Previous.Functions.ContainsByPredicate(
                [&Variable](const FUnrealNetFunctionSpec& Fn)
                { return Fn.Kind == TEXT("Delegate") && Fn.Name == Variable.VarName; }))
            continue;
        if (!Previous.Fields.ContainsByPredicate([&Variable](const FUnrealNetFieldSpec& Field)
                                                 { return Field.Name == Variable.VarName; }))
        {
            Error = FString::Printf(TEXT("Cannot overwrite custom variable %s.%s. Add it to the derived Blueprint."),
                                    *Asset.GetPathName(), *Variable.VarName.ToString());
            return false;
        }
    }
    return true;
}

bool InstancesAndDefaults(UClass* Type, TArray<UObject*>& Objects, FString& Error)
{
    UObject* Defaults = Type->GetDefaultObject();
    if (!IsValid(Defaults) || Defaults->GetClass() != Type)
    {
        Error = TEXT("Missing Blueprint defaults for ") + Type->GetPathName();
        return false;
    }
    // Preserve UObject archetypes and component templates as well as live instances.
    // Their class defaults must be configured first so added fields have a valid source.
    const EObjectFlags Exclude = Type->IsChildOf<AActor>() ? RF_ClassDefaultObject | RF_ArchetypeObject
                                                          : RF_ClassDefaultObject;
    GetObjectsOfClass(Type, Objects, false, Exclude);
    Objects.Insert(Defaults, 0);
    return true;
}

bool CaptureInstances(const TArray<UClass*>& Types, const FUnrealNetClassSpec& Spec, const FUnrealNetClassSpec& Next,
                      FPreviewState& State, FString& Error)
{
    const bool bActorSettings = Spec.HasActorSettings() || Next.HasActorSettings();
    const bool bPlayerSettings = Spec.HasPlayerSettings() || Next.HasPlayerSettings();
    const bool bNetworking = Spec.HasNetworking() || Next.HasNetworking();
    for (UClass* Type : Types)
    {
        TArray<UObject*> Objects;
        if (!InstancesAndDefaults(Type, Objects, Error))
            return false;
        for (UObject* Object : Objects)
        {
            if (!IsValid(Object))
                continue;
            const bool bDefaults = Object->HasAnyFlags(RF_ClassDefaultObject);
            const bool bDeclaringCDO = bDefaults && Type == Types[0];
            if (bDeclaringCDO && !bActorSettings && !bPlayerSettings && !bNetworking)
                continue;
            FInstanceValues& Instance = State.Add(Object->GetPathName());
            if (bNetworking)
            {
                Instance.bSyncReplication = true;
                const auto* Actor = CastChecked<AActor>(Object);
                const auto* Parent = CastChecked<AActor>((bDefaults ? Type->GetSuperClass() : Type)->GetDefaultObject());
                if (!bDeclaringCDO && Actor->GetIsReplicated() != Parent->GetIsReplicated())
                    Instance.ReplicationOverride = Actor->GetIsReplicated();
            }
            if (bPlayerSettings && !Instance.PlayerOverrides.Emplace().Capture(
                                       *CastChecked<AActor>(Object), Spec, Next, bDeclaringCDO, Error))
                return false;
            if (bActorSettings && !Instance.ActorOverrides.Emplace().Capture(
                                      *CastChecked<AActor>(Object), bDeclaringCDO ? &Spec : nullptr, Error))
                return false;
            if (bDeclaringCDO)
                continue;
            if (!CaptureChildVariables(Types[0], Object, Instance, Error))
                return false;
            FValues& Saved = Instance.Managed;
            for (const FUnrealNetFieldSpec& Field : Spec.Fields)
            {
                FProperty* Property = Types[0]->FindPropertyByName(Field.Name);
                if (!MatchesVariable(Property, Field.Kind) || Property->GetOwnerClass() != Types[0])
                {
                    Error = TEXT("Cannot snapshot mismatched C# property ") + Spec.NativeName + TEXT(".") +
                            Field.Name.ToString();
                    return false;
                }
                if (bDefaults && Property->Identical_InContainer(Object, Type->GetSuperClass()->GetDefaultObject()))
                    continue;
                auto& Entry = Saved.Add(Field.Name);
                Entry.Kind = FName(*Field.Kind);
                if (!Entry.Capture(Property, Object))
                {
                    Error = TEXT("Cannot snapshot C# property ") + Spec.NativeName + TEXT(".") + Field.Name.ToString();
                    return false;
                }
            }
        }
    }
    return true;
}

bool ConfigureInstances(UClass* Class, const FUnrealNetClassSpec& Spec, const FPreviewState& State, FString& Error)
{
    TArray<FName> Slots;
    for (const FUnrealNetFieldSpec& Field : Spec.Fields)
        Slots.Add(Field.Name);
    for (const auto& Part : Spec.Components)
    {
        const auto* Property = FindFProperty<FObjectProperty>(Class, Part.Name);
        if (!Property || !Property->PropertyClass->IsChildOf<UActorComponent>())
        {
            Error = TEXT("Missing compiled component property on ") + Spec.ManagedName + TEXT(".") + Part.Name.ToString();
            return false;
        }
        Slots.Add(Part.Name);
    }
    auto ResolveEnum = [&Spec](const FString& Type, FOrbitBlueprintEnum& Out)
    {
        for (const auto& Enum : Spec.Enums)
        {
            if (Enum.Name != Type)
                continue;
            Out.Type = UnrealNetEnums::Find(Type);
            for (const auto& Item : Enum.Entries)
                Out.Values.Add(Item.Value);
            break;
        }
    };
    TMap<FName, FOrbitBlueprintEnum> Enums;
    for (const auto& Field : Spec.Fields)
    {
        FOrbitBlueprintEnum Enum;
        ResolveEnum(Field.Kind, Enum);
        if (Enum.Type)
            Enums.Add(Field.Name, MoveTemp(Enum));
    }
    TArray<FOrbitBlueprintFunction> Functions;
    for (const FUnrealNetFunctionSpec& Method : Spec.Functions)
    {
        const bool bInherited = Functions.Num() < Spec.InheritedFunctionCount;
        auto& Entry = Functions.AddDefaulted_GetRef();
        Entry.Name = Method.Name;
        Entry.Argument = Method.Argument;
        Entry.bReturnsInt = Method.bReturnsInt;
        Entry.bEvent = Method.Kind != TEXT("Callable");
        Entry.bDelegate = Method.Kind == TEXT("Delegate");
        Entry.bDispatch = !Entry.bDelegate && Method.Kind != TEXT("BlueprintImplementableEvent");
        Entry.bRepNotify = Spec.Fields.ContainsByPredicate(
            [&Method](const auto& Field) { return Field.RepNotify == Method.Name; });
        Entry.Result = FName(*Method.Result);
        Entry.ResultStructure = UnrealNetStructs::Find(UnrealNetStructs::ElementName(Method.Result));
        Entry.ResultReferenceClass = UnrealNetFrames::ReferenceClass(Method.Result);
        ResolveEnum(Method.Result, Entry.ResultEnum);
        for (const auto& Param : Method.Parameters)
        {
            auto& Pin = Entry.Parameters.AddDefaulted_GetRef();
            Pin.Name = Param.Name;
            Pin.Type = FName(*Param.Type);
            Pin.Direction = FName(*Param.Direction);
            Pin.Structure = UnrealNetStructs::Find(UnrealNetStructs::ElementName(Param.Type));
            Pin.ReferenceClass = UnrealNetFrames::ReferenceClass(Param.Type);
            ResolveEnum(Param.Type, Pin.Enum);
        }
        const bool bMatches =
            Entry.bDelegate ? Entry.MatchesDelegate(FindFProperty<FMulticastDelegateProperty>(
                                  Class, Entry.Name, bInherited ? EFieldIterationFlags::IncludeSuper
                                                               : EFieldIterationFlags::None))
                            : Entry.Matches(Class->FindFunctionByName(
                                  Entry.Name, bInherited ? EIncludeSuperFlag::IncludeSuper
                                                         : EIncludeSuperFlag::ExcludeSuper));
        if (!bMatches)
        {
            Error = TEXT("Compiled Blueprint did not emit the expected C# signature for ") + Entry.Name.ToString();
            return false;
        }
    }
    // The binding uses the complete slot table, but each declaring class owns the
    // migration of its fields across the entire hierarchy, including CDO overrides.
    const auto LocalFields = Spec.DeclaredVariables();
    const bool bNetworking = Spec.HasNetworking();
    for (UClass* Type : LoadedHierarchy(Class))
    {
        TArray<UObject*> Objects;
        if (!InstancesAndDefaults(Type, Objects, Error))
            return false;
        for (UObject* Object : Objects)
        {
            if (!IsValid(Object))
                continue;
            const bool bDefaults = Object->HasAnyFlags(RF_ClassDefaultObject);
            // Reinstancing strips this flag, but the level serializer requires it to copy a transient actor into PIE.
            if (!Spec.IsObject() && !Object->IsTemplate() && Class->GetOutermost() == GetTransientPackage() &&
                Object->HasAnyFlags(RF_Transient))
                Object->SetFlags(RF_NonPIEDuplicateTransient);
            const UObject* Defaults = !bDefaults
                                          ? Type->GetDefaultObject()
                                          : (Type == Class ? nullptr : Type->GetSuperClass()->GetDefaultObject());
            const FInstanceValues* Instance = State.Find(Object->GetPathName());
            const bool bNetworkCDO = bNetworking && bDefaults && Type == Class;
            if (bNetworkCDO || (Instance && Instance->bSyncReplication))
            {
                // Apply the generated default first. A user's child Blueprint may explicitly opt out.
                auto* Actor = CastChecked<AActor>(Object);
                const auto* Parent = CastChecked<AActor>((bDefaults ? Type->GetSuperClass() : Type)->GetDefaultObject());
                const bool bInherited = bNetworkCDO || Parent->GetIsReplicated();
                const bool bEnabled = Instance ? Instance->ReplicationOverride.Get(bInherited) : bInherited;
                if (Actor->GetIsReplicated() != bEnabled)
                    Actor->SetReplicates(bEnabled);
                if (Actor->GetIsReplicated() != bEnabled)
                {
                    Error = TEXT("Failed to configure replication on ") + Actor->GetPathName();
                    return false;
                }
            }
            if (Instance && Instance->PlayerOverrides.IsSet() &&
                !Instance->PlayerOverrides->Apply(*CastChecked<AActor>(Object), Spec, bDefaults && Type == Class, Error))
                return false;
            if (Instance && Instance->ActorOverrides.IsSet() &&
                !Instance->ActorOverrides->Apply(*CastChecked<AActor>(Object), bDefaults && Type == Class ? &Spec : nullptr, Error))
                return false;
            if (Instance && !RestoreChildVariables(Class, Object, *Instance, Error))
                return false;
            const FValues* Saved = Instance ? &Instance->Managed : nullptr;
            for (const FUnrealNetFieldSpec& Field : LocalFields)
            {
                FProperty* Property = Class->FindPropertyByName(Field.Name);
                const auto* Entry = Saved ? Saved->Find(Field.Name) : nullptr;
                if (Saved && !Entry && !Field.FormerName.IsNone())
                    Entry = Saved->Find(Field.FormerName);
                const bool bRestore = Entry && Entry->Kind == FName(*Field.Kind);
                if (!MatchesVariable(Property, Field.Kind) || Property->GetOwnerClass() != Class ||
                    (bRestore && (!Entry->Matches(Property) || !Entry->Restore(Property, Object))) ||
                    (!bRestore && !Defaults && IsScalar(Field.Kind) &&
                     !Property->ImportText_InContainer(*Field.DefaultValue, Object, Object, PPF_None)))
                {
                    Error =
                        FString::Printf(TEXT("Failed to initialize %s.%s"), *Spec.NativeName, *Field.Name.ToString());
                    return false;
                }
                if (bRestore)
                    continue;
                if (Defaults)
                    Property->CopyCompleteValue_InContainer(Object, Defaults);
                else if (!IsScalar(Field.Kind))
                    Property->ClearValue_InContainer(Object);
            }
            auto Configure = [&](auto* Host)
            {
                Host->ConfigureScript(Spec.ManagedName, Spec.Schema, Slots, Functions, Enums, Class);
            };
            switch (Spec.Kind)
            {
            case EUnrealNetClassKind::Actor:
                if (!VisitOrbitBlueprintActor(Object, [&](auto* Actor)
                    {
                        Actor->ConfigureScript(Spec.ManagedName, Spec.Schema, Slots, Functions, Enums, Class,
                                               Spec.Components.Num(), Spec.bManagedDamage);
                        return true;
                    }))
                {
                    Error = TEXT("Unexpected C# Actor host: ") + Spec.ManagedName;
                    return false;
                }
                break;
            case EUnrealNetClassKind::ActorComponent:
                Configure(CastChecked<UOrbitBlueprintComponent>(Object));
                break;
            case EUnrealNetClassKind::SceneComponent:
                Configure(CastChecked<UOrbitBlueprintSceneComponent>(Object));
                break;
            case EUnrealNetClassKind::Object:
                Configure(CastChecked<UOrbitBlueprintObject>(Object));
                break;
            }
        }
        // The managed descriptor is installed after Blueprint compilation has cached the native CDO differences.
        CastChecked<UBlueprintGeneratedClass>(Type)->UpdateCustomPropertyListForPostConstruction();
    }
    return true;
}

bool CompileLayout(UBlueprint* Blueprint, const FUnrealNetClassSpec& Spec, FString& Error)
{
    Blueprint->bGenerateAbstractClass = Spec.bAbstract;
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipSave |
                                                            EBlueprintCompileOptions::SkipFiBSearchMetaUpdate);
    HideGeneratedComponent(Blueprint->GeneratedClass.Get());
    const auto* Generated = Cast<UBlueprintGeneratedClass>(Blueprint->GeneratedClass.Get());
    if (!Generated || Blueprint->Status == BS_Error || Generated->HasAnyClassFlags(CLASS_Abstract) != Spec.bAbstract ||
        !Blueprint->ParentClass || Generated->GetSuperClass() != Spec.ParentClass())
    {
        Error = TEXT("Failed to compile editor Blueprint for ") + Spec.ManagedName;
        return false;
    }
    return UnrealNetFunctions::BindInterfaces(Blueprint, Spec, Error);
}

bool ApplyLayout(UBlueprint* Blueprint, const FUnrealNetClassSpec& Spec, const TArray<FBPVariableDescription>& Identity,
                 const FPreviewState& State, FString& Error)
{
    TArray<FBPVariableDescription> Variables;
    for (const FUnrealNetFieldSpec& Field : Spec.DeclaredVariables())
    {
        const auto* Previous = Identity.FindByPredicate(
            [&Field](const FBPVariableDescription& Item) { return Item.VarName == Field.Name; });
        if (!Previous && !Field.FormerName.IsNone())
            Previous = Identity.FindByPredicate(
                [&Field](const FBPVariableDescription& Item) { return Item.VarName == Field.FormerName; });
        auto Variable = DescribeVariable(Field, Previous);
        if (Variable.VarType.PinCategory.IsNone())
        {
            Error = TEXT("Cannot resolve Blueprint type for ") + Spec.ManagedName + TEXT(".") + Field.Name.ToString();
            return false;
        }
        Variables.Add(MoveTemp(Variable));
    }

    for (const auto& Variable : Blueprint->NewVariables)
        if (Variable.VarType.PinCategory == UEdGraphSchema_K2::PC_MCDelegate)
            Variables.Add(Variable);

    // A direct type change would make UE convert the old CDO and instance values before we can restore them.
    const int32 Retyped = Blueprint->NewVariables.RemoveAll([&Variables](const FBPVariableDescription& Old) {
        return Variables.ContainsByPredicate([&Old](const FBPVariableDescription& Next) {
            return Old.VarName == Next.VarName && Old.VarType != Next.VarType;
        });
    });
    if (Retyped && !CompileLayout(Blueprint, Spec, Error))
        return false;

    Blueprint->NewVariables = MoveTemp(Variables);
    if (!CompileLayout(Blueprint, Spec, Error))
        return false;
    if (!Spec.MatchesPropertyMetadata(*Blueprint))
    {
        Error = TEXT("Compiled Blueprint did not preserve C# property metadata for ") + Spec.ManagedName;
        return false;
    }
    return ConfigureInstances(Blueprint->GeneratedClass.Get(), Spec, State, Error);
}
} // namespace

bool FUnrealNetClassSpec::MatchesPropertyMetadata(const UBlueprint& Asset) const
{
    const UClass* Class = Asset.GeneratedClass.Get();
    const EPropertyFlags Mask = CPF_Edit | CPF_BlueprintVisible | CPF_BlueprintReadOnly | CPF_EditConst |
                                CPF_DisableEditOnTemplate | CPF_DisableEditOnInstance | CPF_Net | CPF_RepNotify;
    for (const auto& Field : DeclaredVariables())
    {
        const auto* Variable = Asset.NewVariables.FindByPredicate(
            [&Field](const FBPVariableDescription& Item) { return Item.VarName == Field.Name; });
        const FProperty* Property = Class->FindPropertyByName(Field.Name);
        if (!Variable || !Property || Property->GetOwnerClass() != Class ||
            (!FUnrealNetClassSpec::WeakTarget(Field.Kind).IsEmpty() &&
             (!Variable->VarType.bIsWeakPointer || !Property->IsA<FWeakObjectProperty>())) ||
            (Field.Kind == TEXT("TSubclassOf<AActor>") && !MatchesVariable(Property, Field.Kind)) ||
            (Variable->PropertyFlags & Mask) != VariableFlags(Field) ||
            (Property->GetPropertyFlags() & Mask) != VariableFlags(Field) ||
            Variable->RepNotifyFunc != Field.RepNotify || Property->RepNotifyFunc != Field.RepNotify ||
            Variable->ReplicationCondition != Field.Condition || Property->GetBlueprintReplicationCondition() != Field.Condition ||
            !Variable->Category.ToString().Equals(Field.Category, ESearchCase::CaseSensitive) ||
            !Property->GetMetaData(TEXT("Category")).Equals(Field.Category, ESearchCase::CaseSensitive))
            return false;
        const auto Matches = [Variable, Property](FName Key, const FString& Expected)
        {
            if (Expected.IsEmpty())
                return !Variable->HasMetaData(Key) && !Property->HasMetaData(Key);
            return Variable->HasMetaData(Key) &&
                   Variable->GetMetaData(Key).Equals(Expected, ESearchCase::CaseSensitive) &&
                   Property->GetMetaData(Key).Equals(Expected, ESearchCase::CaseSensitive);
        };
        if (!Matches(TEXT("EditCondition"), Field.EditCondition) || !Matches(TEXT("ToolTip"), Field.ToolTip) ||
            !Matches(TEXT("ClampMin"), Field.ClampMin) || !Matches(TEXT("ClampMax"), Field.ClampMax))
            return false;
    }
    for (const auto& Method : Functions)
    {
        if (Method.Kind == TEXT("Delegate"))
            continue;
        const UFunction* Function = Class->FindFunctionByName(Method.Name);
        if (!Function || (Function->FunctionFlags & FUNC_NetFuncFlags) != Method.NetFlags())
            return false;
    }
    return true;
}

struct FUnrealNetDynamicUpdate
{
    FUnrealNetClassSpec Candidate;
    TArray<FBPVariableDescription> OriginalVariables;
    FPreviewState OriginalInstances;
};

FUnrealNetDynamicClass::FUnrealNetDynamicClass() = default;
FUnrealNetDynamicClass::~FUnrealNetDynamicClass() = default;

void FUnrealNetDynamicClass::Attach(UBlueprint* Asset, const FUnrealNetClassSpec& Previous)
{
    check(IsInGameThread() && !Pending);
    Blueprint.Reset(Asset);
    Active = Previous;
    HideGeneratedComponent(GetClass());
}

UBlueprint* FUnrealNetDynamicClass::GetBlueprint() const
{
    return Blueprint.Get();
}

UClass* FUnrealNetDynamicClass::GetClass() const
{
    return Blueprint.IsValid() ? Blueprint->GeneratedClass.Get() : nullptr;
}

bool FUnrealNetDynamicClass::EnsureClass(const FUnrealNetClassSpec& Spec, FString& Error)
{
    check(IsInGameThread());
    if (Pending)
    {
        Error = TEXT("Another edit is pending for ") + Spec.ManagedName;
        return false;
    }
    UClass* Parent = Spec.ParentClass();
    if (!IsValid(Parent) || !Parent->IsChildOf(Spec.NativeRoot()) ||
        !FKismetEditorUtilities::CanCreateBlueprintOfClass(Parent))
    {
        Error = TEXT("Expected a Blueprintable parent for ") + Spec.ManagedName;
        return false;
    }
    if (!Blueprint.IsValid())
    {
        UPackage* Outer = GetTransientPackage();
        const FName BaseName(*(TEXT("UnrealNet_") + Spec.NativeName.RightChop(1)));
        const FName UniqueName = MakeUniqueObjectName(Outer, UBlueprint::StaticClass(), BaseName);
        Blueprint.Reset(FKismetEditorUtilities::CreateBlueprint(Parent, Outer, UniqueName, BPTYPE_Normal));
        if (!GetClass())
        {
            Blueprint.Reset();
            Error = TEXT("Failed to create editor Blueprint for ") + Spec.ManagedName;
            return false;
        }
        Blueprint->SetFlags(RF_Transient);
        Blueprint->ClearFlags(RF_Standalone);
        HideGeneratedComponent(GetClass());
    }

    if (!Cast<UBlueprintGeneratedClass>(GetClass()) || Blueprint->ParentClass != Parent ||
        GetClass()->GetSuperClass() != Parent)
    {
        Error = FString::Printf(TEXT("Expected a managed Blueprint derived directly from %s: %s"),
                                *Parent->GetName(), *Spec.ManagedName);
        return false;
    }
    return true;
}

bool FUnrealNetDynamicClass::PrepareUpdate(const FUnrealNetClassSpec& Spec, FString& Error)
{
    if (!EnsureClass(Spec, Error))
        return false;
    // A base may already have been recompiled with a different set of fields.
    // The old inherited slots no longer describe the live Blueprint layout.
    const FUnrealNetClassSpec Previous = Active.Declared();
    const FUnrealNetClassSpec Declared = Spec.Declared();
    if (Blueprint->GetOutermost() != GetTransientPackage() &&
        !ValidateGeneratedVariables(*Blueprint.Get(), Previous, Error))
        return false;
    const TArray<UClass*> Types = LoadedHierarchy(GetClass());
    if (!ValidateDerivedNames(Types, Declared, Error) ||
        !UnrealNetDefaults::Validate(Blueprint.Get(), Previous, Declared, Error))
        return false;
    Pending = MakeUnique<FUnrealNetDynamicUpdate>();
    Pending->Candidate = Spec;
    Pending->OriginalVariables = Blueprint->NewVariables;
    if (!CaptureInstances(Types, Previous, Declared, Pending->OriginalInstances, Error))
    {
        Pending.Reset();
        return false;
    }
    return true;
}

bool FUnrealNetDynamicClass::ApplyUpdate(FString& Error)
{
    check(Pending);
    const auto& Spec = Pending->Candidate;
    return ((!Active.HasConstructionNodes() && !Spec.HasConstructionNodes()) ||
            UnrealNetDefaults::Sync(Blueprint.Get(), Spec, Error)) &&
           UnrealNetFunctions::Sync(Blueprint.Get(), Active.Declared(), Spec.Declared(), Error) &&
           ApplyLayout(Blueprint.Get(), Spec, Pending->OriginalVariables, Pending->OriginalInstances, Error);
}

void FUnrealNetDynamicClass::Commit()
{
    if (Pending)
    {
        Active = MoveTemp(Pending->Candidate);
        Pending.Reset();
    }
}

bool FUnrealNetDynamicClass::Rollback(FString& Error)
{
    if (!Pending)
        return true;
    if (Active.Schema &&
        ((Active.HasConstructionNodes() || Pending->Candidate.HasConstructionNodes()) &&
             !UnrealNetDefaults::Sync(Blueprint.Get(), Active, Error) ||
         !UnrealNetFunctions::Sync(Blueprint.Get(), Pending->Candidate.Declared(), Active.Declared(), Error) ||
         !ApplyLayout(Blueprint.Get(), Active, Pending->OriginalVariables, Pending->OriginalInstances, Error)))
        return false;
    Pending.Reset();
    return true;
}
