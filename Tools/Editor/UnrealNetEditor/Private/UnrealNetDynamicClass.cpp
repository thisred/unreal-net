#include "UnrealNetDynamicClass.h"
#include "UnrealNetFunctionGraphs.h"
#include "UnrealNetEnums.h"
#include "UnrealNetFrameGraphs.h"
#include "UnrealNetStructs.h"
#include "Misc/TVariant.h"
#include "StructUtils/InstancedStruct.h"

#include "EdGraphSchema_K2.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "OrbitManagedActor.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include "UnrealNetClassSpec.h"

namespace
{
bool IsScalar(const FString& Kind)
{
    return Kind == TEXT("int32") || Kind == TEXT("float") || Kind == TEXT("bool");
}

FBPVariableDescription DescribeVariable(const FUnrealNetFieldSpec& Field, const FBPVariableDescription* Previous)
{
    FBPVariableDescription Variable;
    Variable.VarName = Field.Name;
    Variable.FriendlyName = FName::NameToDisplayString(Field.Name.ToString(), Field.Kind == TEXT("bool"));
    Variable.Category = FText::FromString(TEXT("C#"));
    Variable.PropertyFlags = CPF_Edit | CPF_BlueprintVisible;
    if (!Field.bLive)
    {
        Variable.PropertyFlags |= CPF_BlueprintReadOnly;
    }
    UnrealNetFrames::PinType(Field.Kind, false, Variable.VarType);
    Variable.VarGuid = Previous && Previous->VarType == Variable.VarType ? Previous->VarGuid : FGuid::NewGuid();
    if (IsScalar(Field.Kind))
        Variable.DefaultValue = Field.DefaultValue;
    return Variable;
}

struct FStoredStruct
{
    FInstancedStruct Data;
    TArray<FSoftObjectPath> References;

    FStoredStruct(const UScriptStruct* Type, const uint8* Source)
    {
        Data.InitializeAs(Type, Source);
        // A copied struct may reference actors that Kismet is about to replace, including through nested members.
        for (TPropertyValueIterator<FObjectProperty> It(Type, Data.GetMutableMemory()); It; ++It)
        {
            References.Emplace(It.Key()->GetObjectPropertyValue(It.Value()));
            It.Key()->SetObjectPropertyValue(const_cast<void*>(It.Value()), nullptr);
        }
    }

    bool Restore(const UScriptStruct* Type, void* Target) const
    {
        if (Data.GetScriptStruct() != Type)
            return false;
        Type->CopyScriptStruct(Target, Data.GetMemory());
        int32 Index = 0;
        for (TPropertyValueIterator<FObjectProperty> It(Type, Target); It; ++It)
        {
            if (!References.IsValidIndex(Index))
                return false;
            const auto& Path = References[Index++];
            UObject* Object = Path.ResolveObject();
            if (!Path.IsNull() && (!IsValid(Object) || !Object->IsA(It.Key()->PropertyClass)))
                return false;
            It.Key()->SetObjectPropertyValue(const_cast<void*>(It.Value()), Object);
        }
        return Index == References.Num();
    }
};

// UE may convert numeric values on a type change. Only carry exactly compatible fields across the reinstance.
struct FStoredField
{
    FName Kind;
    TVariant<uint32, FString, TArray<int32>, TMap<int32, int32>, TSet<int32>, FSoftObjectPath, FStoredStruct,
             TArray<FStoredStruct>>
        Value;

    void Capture(const FProperty* Field, UObject* Object)
    {
        if (const auto* Struct = CastField<FStructProperty>(Field))
            Value.Emplace<FStoredStruct>(Struct->Struct.Get(), Field->ContainerPtrToValuePtr<uint8>(Object));
        else if (Field->IsA<FMapProperty>())
            Value.Set<TMap<int32, int32>>(*Field->ContainerPtrToValuePtr<TMap<int32, int32>>(Object));
        else if (Field->IsA<FSetProperty>())
            Value.Set<TSet<int32>>(*Field->ContainerPtrToValuePtr<TSet<int32>>(Object));
        else if (const auto* Reference = CastField<FObjectProperty>(Field))
            Value.Set<FSoftObjectPath>(FSoftObjectPath(Reference->GetObjectPropertyValue_InContainer(Object)));
        else if (const auto* Array = CastField<FArrayProperty>(Field))
        {
            if (const auto* Item = CastField<FStructProperty>(Array->Inner))
            {
                // Reinstancing destroys the old FArrayProperty. Own each element, including nested strings and arrays.
                FScriptArrayHelper Source(Array, Array->ContainerPtrToValuePtr<void>(Object));
                TArray<FStoredStruct> Copies;
                Copies.Reserve(Source.Num());
                for (int32 Index = 0; Index < Source.Num(); ++Index)
                    Copies.Emplace(Item->Struct.Get(), Source.GetRawPtr(Index));
                Value.Set<TArray<FStoredStruct>>(MoveTemp(Copies));
            }
            else
                Value.Set<TArray<int32>>(*Field->ContainerPtrToValuePtr<TArray<int32>>(Object));
        }
        else if (Field->IsA<FStrProperty>())
            Value.Set<FString>(*Field->ContainerPtrToValuePtr<FString>(Object));
        else if (const auto* Bool = CastField<FBoolProperty>(Field))
            Value.Set<uint32>(Bool->GetPropertyValue_InContainer(Object) ? 1u : 0u);
        else if (const auto* Byte = CastField<FByteProperty>(Field))
            Value.Set<uint32>(Byte->GetPropertyValue_InContainer(Object));
        else
            Field->GetSingleValue_InContainer(Object, &Value.Get<uint32>(), 0);
    }

    bool Restore(const FProperty* Field, UObject* Object) const
    {
        if (const auto* Struct = CastField<FStructProperty>(Field))
            return Value.Get<FStoredStruct>().Restore(Struct->Struct.Get(),
                                                      Field->ContainerPtrToValuePtr<void>(Object));
        else if (Field->IsA<FMapProperty>())
            *Field->ContainerPtrToValuePtr<TMap<int32, int32>>(Object) = Value.Get<TMap<int32, int32>>();
        else if (Field->IsA<FSetProperty>())
            *Field->ContainerPtrToValuePtr<TSet<int32>>(Object) = Value.Get<TSet<int32>>();
        else if (const auto* Reference = CastField<FObjectProperty>(Field))
        {
            // A referenced level Actor may itself have been replaced by Kismet.
            const auto& Path = Value.Get<FSoftObjectPath>();
            UObject* Target = Path.ResolveObject();
            if (!Path.IsNull() && (!IsValid(Target) || !Target->IsA(Reference->PropertyClass)))
                return false;
            Reference->SetObjectPropertyValue_InContainer(Object, Target);
        }
        else if (const auto* Array = CastField<FArrayProperty>(Field))
        {
            if (const auto* Item = CastField<FStructProperty>(Array->Inner))
            {
                const auto& Copies = Value.Get<TArray<FStoredStruct>>();
                FScriptArrayHelper Target(Array, Array->ContainerPtrToValuePtr<void>(Object));
                Target.Resize(Copies.Num());
                for (int32 Index = 0; Index < Copies.Num(); ++Index)
                    if (!Copies[Index].Restore(Item->Struct.Get(), Target.GetRawPtr(Index)))
                        return false;
            }
            else
                *Field->ContainerPtrToValuePtr<TArray<int32>>(Object) = Value.Get<TArray<int32>>();
        }
        else if (Field->IsA<FStrProperty>())
            *Field->ContainerPtrToValuePtr<FString>(Object) = Value.Get<FString>();
        else if (const auto* Bool = CastField<FBoolProperty>(Field))
            Bool->SetPropertyValue_InContainer(Object, Value.Get<uint32>() != 0);
        else if (const auto* Byte = CastField<FByteProperty>(Field))
            Byte->SetPropertyValue_InContainer(Object, static_cast<uint8>(Value.Get<uint32>()));
        else
            Field->SetSingleValue_InContainer(Object, &Value.Get<uint32>(), 0);
        return true;
    }
};
using FValues = TMap<FName, FStoredField>;
struct FInstanceValues
{
    FValues Managed;
    TMap<FName, TPair<FString, FString>> ChildVariables;
};
using FPreviewState = TMap<FString, FInstanceValues>;

// Recompiling a parent can reconstruct actors from the child CDO. Keep the values of simple
// Blueprint variables independently of the managed slot order and of their old byte offsets.
void CaptureChildVariables(UClass* Parent, UObject* Object, FInstanceValues& Saved)
{
    for (UClass* Type = Object->GetClass(); Type && Type != Parent; Type = Type->GetSuperClass())
    {
        const auto* Blueprint = Cast<UBlueprint>(Type->ClassGeneratedBy);
        if (!Blueprint)
            continue;
        for (const FBPVariableDescription& Variable : Blueprint->NewVariables)
        {
            const FProperty* Property = Type->FindPropertyByName(Variable.VarName);
            if (!Property || Property->GetOwnerClass() != Type || Property->HasAnyPropertyFlags(CPF_Transient) ||
                !(Property->IsA<FNumericProperty>() || Property->IsA<FBoolProperty>() ||
                  Property->IsA<FNameProperty>() || Property->IsA<FStrProperty>() || Property->IsA<FEnumProperty>()))
                continue;
            FString Value;
            if (Property->ExportText_InContainer(0, Value, Object, nullptr, Object, PPF_Delimited))
                Saved.ChildVariables.Emplace(Variable.VarName,
                                             TPair<FString, FString>(Property->GetCPPType(), MoveTemp(Value)));
        }
    }
}

bool RestoreChildVariables(UClass* Parent, UObject* Object, const FInstanceValues& Saved, FString& Error)
{
    for (const auto& Entry : Saved.ChildVariables)
    {
        const FProperty* Property = Object->GetClass()->FindPropertyByName(Entry.Key);
        if (!Property || Property->GetOwnerClass() == Parent || Property->GetCPPType() != Entry.Value.Key ||
            !Property->ImportText_InContainer(*Entry.Value.Value, Object, Object, PPF_Delimited))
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

TArray<UObject*> InstancesAndDefaults(UClass* Type)
{
    TArray<UObject*> Objects;
    GetObjectsOfClass(Type, Objects, false, RF_ClassDefaultObject | RF_ArchetypeObject);
    Objects.Insert(Type->GetDefaultObject(), 0);
    return Objects;
}

FPreviewState CaptureInstances(const TArray<UClass*>& Types, const FUnrealNetClassSpec& Spec)
{
    FPreviewState State;
    for (UClass* Type : Types)
    {
        for (UObject* Object : InstancesAndDefaults(Type))
        {
            if (!IsValid(Object))
                continue;
            const bool bDefaults = Object->HasAnyFlags(RF_ClassDefaultObject);
            if (bDefaults && Type == Types[0])
                continue;
            FInstanceValues& Instance = State.Add(Object->GetPathName());
            CaptureChildVariables(Types[0], Object, Instance);
            FValues& Saved = Instance.Managed;
            for (const FUnrealNetFieldSpec& Field : Spec.Fields)
            {
                const FProperty* Property = Types[0]->FindPropertyByName(Field.Name);
                if (!UnrealNetStructs::MatchesProperty(Property, Field.Kind) ||
                    (bDefaults && Property->Identical_InContainer(Object, Type->GetSuperClass()->GetDefaultObject())))
                    continue;
                auto& Entry = Saved.Add(Field.Name);
                Entry.Kind = FName(*Field.Kind);
                Entry.Capture(Property, Object);
            }
        }
    }
    return State;
}

bool ConfigureInstances(UClass* Class, const FUnrealNetClassSpec& Spec, const FPreviewState& State, FString& Error)
{
    TArray<FName> Slots;
    for (const FUnrealNetFieldSpec& Field : Spec.Fields)
        Slots.Add(Field.Name);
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
        auto& Entry = Functions.AddDefaulted_GetRef();
        Entry.Name = Method.Name;
        Entry.Argument = Method.Argument;
        Entry.bReturnsInt = Method.bReturnsInt;
        Entry.bEvent = Method.Kind != TEXT("Callable");
        Entry.bDelegate = Method.Kind == TEXT("Delegate");
        Entry.bDispatch = !Entry.bDelegate && Method.Kind != TEXT("BlueprintImplementableEvent");
        Entry.Result = FName(*Method.Result);
        Entry.ResultStructure = UnrealNetStructs::Find(UnrealNetStructs::ElementName(Method.Result));
        ResolveEnum(Method.Result, Entry.ResultEnum);
        for (const auto& Param : Method.Parameters)
        {
            auto& Pin = Entry.Parameters.AddDefaulted_GetRef();
            Pin.Name = Param.Name;
            Pin.Type = FName(*Param.Type);
            Pin.Direction = FName(*Param.Direction);
            Pin.Structure = UnrealNetStructs::Find(UnrealNetStructs::ElementName(Param.Type));
            ResolveEnum(Param.Type, Pin.Enum);
        }
        const bool bMatches =
            Entry.bDelegate ? Entry.MatchesDelegate(FindFProperty<FMulticastDelegateProperty>(
                                  Class, Entry.Name, EFieldIterationFlags::None))
                            : Entry.Matches(Class->FindFunctionByName(Entry.Name, EIncludeSuperFlag::ExcludeSuper));
        if (!bMatches)
        {
            Error = TEXT("Compiled Blueprint did not emit the expected C# signature for ") + Entry.Name.ToString();
            return false;
        }
    }
    for (UClass* Type : LoadedHierarchy(Class))
    {
        for (UObject* Object : InstancesAndDefaults(Type))
        {
            if (!IsValid(Object))
                continue;
            const bool bDefaults = Object->HasAnyFlags(RF_ClassDefaultObject);
            // Reinstancing strips this flag, but the level serializer requires it to copy a transient actor into PIE.
            if (!bDefaults && Class->GetOutermost() == GetTransientPackage() && Object->HasAnyFlags(RF_Transient))
                Object->SetFlags(RF_NonPIEDuplicateTransient);
            const UObject* Defaults = !bDefaults
                                          ? Type->GetDefaultObject()
                                          : (Type == Class ? nullptr : Type->GetSuperClass()->GetDefaultObject());
            const FInstanceValues* Instance = State.Find(Object->GetPathName());
            if (Instance && !RestoreChildVariables(Class, Object, *Instance, Error))
                return false;
            const FValues* Saved = Instance ? &Instance->Managed : nullptr;
            for (const FUnrealNetFieldSpec& Field : Spec.Fields)
            {
                const FProperty* Property = Class->FindPropertyByName(Field.Name);
                const auto* Entry = Saved ? Saved->Find(Field.Name) : nullptr;
                const bool bRestore = Entry && Entry->Kind == FName(*Field.Kind);
                if (!UnrealNetStructs::MatchesProperty(Property, Field.Kind) ||
                    (bRestore && !Entry->Restore(Property, Object)) ||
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
            CastChecked<AOrbitBlueprintActor>(Object)->ConfigureScript(Spec.ManagedName, Spec.Schema, Slots, Functions,
                                                                       Enums);
        }
        // The managed descriptor is installed after Blueprint compilation has cached the native CDO differences.
        CastChecked<UBlueprintGeneratedClass>(Type)->UpdateCustomPropertyListForPostConstruction();
    }
    return true;
}

bool CompileLayout(UBlueprint* Blueprint, const FUnrealNetClassSpec& Spec, FString& Error)
{
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipSave |
                                                            EBlueprintCompileOptions::SkipFiBSearchMetaUpdate);
    if (!Blueprint->GeneratedClass || Blueprint->Status == BS_Error ||
        Blueprint->GeneratedClass->HasAnyClassFlags(CLASS_Abstract))
    {
        Error = TEXT("Failed to compile editor Blueprint for ") + Spec.ManagedName;
        return false;
    }
    return true;
}

bool ApplyLayout(UBlueprint* Blueprint, const FUnrealNetClassSpec& Spec, const TArray<FBPVariableDescription>& Identity,
                 const FPreviewState& State, FString& Error)
{
    TArray<FBPVariableDescription> Variables;
    for (const FUnrealNetFieldSpec& Field : Spec.Fields)
    {
        const auto* Previous = Identity.FindByPredicate(
            [&Field](const FBPVariableDescription& Item) { return Item.VarName == Field.Name; });
        Variables.Add(DescribeVariable(Field, Previous));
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
    return CompileLayout(Blueprint, Spec, Error) &&
           ConfigureInstances(Blueprint->GeneratedClass.Get(), Spec, State, Error);
}
} // namespace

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
}

UBlueprint* FUnrealNetDynamicClass::GetBlueprint() const
{
    return Blueprint.Get();
}

UClass* FUnrealNetDynamicClass::GetClass() const
{
    return Blueprint.IsValid() ? Blueprint->GeneratedClass.Get() : nullptr;
}

bool FUnrealNetDynamicClass::Update(const FUnrealNetClassSpec& Spec, FString& Error)
{
    check(IsInGameThread());
    if (Pending)
    {
        Error = TEXT("Another edit is pending for ") + Spec.ManagedName;
        return false;
    }
    if (!Blueprint.IsValid())
    {
        UPackage* Outer = GetTransientPackage();
        const FName BaseName(*(TEXT("UnrealNet_") + Spec.NativeName.RightChop(1)));
        const FName UniqueName = MakeUniqueObjectName(Outer, UBlueprint::StaticClass(), BaseName);
        Blueprint.Reset(FKismetEditorUtilities::CreateBlueprint(AOrbitBlueprintActor::StaticClass(), Outer, UniqueName,
                                                                BPTYPE_Normal));
        if (!GetClass())
        {
            Blueprint.Reset();
            Error = TEXT("Failed to create editor Blueprint for ") + Spec.ManagedName;
            return false;
        }
        Blueprint->SetFlags(RF_Transient);
        Blueprint->ClearFlags(RF_Standalone);
    }

    if (!GetClass() || Blueprint->ParentClass != AOrbitBlueprintActor::StaticClass() ||
        !Cast<UBlueprintGeneratedClass>(GetClass()) || !GetClass()->IsChildOf(AOrbitBlueprintActor::StaticClass()))
    {
        Error = TEXT("Expected a managed Blueprint derived directly from AOrbitBlueprintActor: ") + Spec.ManagedName;
        return false;
    }
    if (Blueprint->GetOutermost() != GetTransientPackage() &&
        !ValidateGeneratedVariables(*Blueprint.Get(), Active, Error))
        return false;
    const TArray<UClass*> Types = LoadedHierarchy(GetClass());
    if (!ValidateDerivedNames(Types, Spec, Error))
        return false;
    Pending = MakeUnique<FUnrealNetDynamicUpdate>();
    Pending->Candidate = Spec;
    Pending->OriginalVariables = Blueprint->NewVariables;
    Pending->OriginalInstances = CaptureInstances(Types, Active);
    return UnrealNetFunctions::Sync(Blueprint.Get(), Active, Spec, Error) &&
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
        (!UnrealNetFunctions::Sync(Blueprint.Get(), Pending->Candidate, Active, Error) ||
         !ApplyLayout(Blueprint.Get(), Active, Pending->OriginalVariables, Pending->OriginalInstances, Error)))
        return false;
    Pending.Reset();
    return true;
}
