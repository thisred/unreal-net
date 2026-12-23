#include "UnrealNetDynamicClass.h"

#include "EdGraphSchema_K2.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetDynamicActor.h"

namespace
{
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
    if (Field.Kind == TEXT("float"))
    {
        Variable.VarType.PinCategory = UEdGraphSchema_K2::PC_Real;
        Variable.VarType.PinSubCategory = UEdGraphSchema_K2::PC_Float;
    }
    else
    {
        Variable.VarType.PinCategory =
            Field.Kind == TEXT("int32") ? UEdGraphSchema_K2::PC_Int : UEdGraphSchema_K2::PC_Boolean;
    }
    Variable.VarGuid = Previous && Previous->VarType == Variable.VarType ? Previous->VarGuid : FGuid::NewGuid();
    Variable.DefaultValue = Field.DefaultValue;
    return Variable;
}

bool MatchesKind(const FProperty* Property, const FString& Kind)
{
    return Property && ((Kind == TEXT("int32") && Property->IsA<FIntProperty>()) ||
                        (Kind == TEXT("float") && Property->IsA<FFloatProperty>()) ||
                        (Kind == TEXT("bool") && Property->IsA<FBoolProperty>()));
}

// UE may convert numeric values on a type change. Only carry exactly compatible fields across the reinstance.
using FValues = TMap<FName, TPair<FName, uint32>>;
using FPreviewState = TMap<FString, FValues>;

FPreviewState CaptureInstances(UClass* Class, const FUnrealNetClassSpec& Spec)
{
    FPreviewState State;
    TArray<UObject*> Objects;
    GetObjectsOfClass(Class, Objects, false, RF_ClassDefaultObject | RF_ArchetypeObject);
    for (UObject* Object : Objects)
    {
        if (!IsValid(Object))
        {
            continue;
        }
        FValues& Saved = State.Add(Object->GetPathName());
        for (const FUnrealNetFieldSpec& Field : Spec.Fields)
        {
            const FProperty* Property = Class->FindPropertyByName(Field.Name);
            if (MatchesKind(Property, Field.Kind))
            {
                uint32& Bits = Saved.Add(Field.Name, TPair<FName, uint32>(FName(*Field.Kind), 0u)).Value;
                if (const auto* Bool = CastField<FBoolProperty>(Property))
                    Bits = Bool->GetPropertyValue_InContainer(Object) ? 1u : 0u;
                else
                    Property->GetSingleValue_InContainer(Object, &Bits, 0);
            }
        }
    }
    return State;
}

bool ConfigureInstances(UClass* Class, const FUnrealNetClassSpec& Spec, const FPreviewState& State, FString& Error)
{
    TArray<UObject*> Objects;
    GetObjectsOfClass(Class, Objects, false, RF_ClassDefaultObject | RF_ArchetypeObject);
    Objects.Add(Class->GetDefaultObject());
    for (UObject* Object : Objects)
    {
        if (!IsValid(Object))
        {
            continue;
        }
        // Reinstancing strips this flag, but the level serializer requires it to copy a transient actor into PIE.
        if (Object->HasAnyFlags(RF_Transient) && !Object->HasAnyFlags(RF_ClassDefaultObject))
            Object->SetFlags(RF_NonPIEDuplicateTransient);
        const FValues* Saved = State.Find(Object->GetPathName());
        for (const FUnrealNetFieldSpec& Field : Spec.Fields)
        {
            const FProperty* Property = Class->FindPropertyByName(Field.Name);
            const auto* Entry = Saved ? Saved->Find(Field.Name) : nullptr;
            const uint32* Bits = Entry && Entry->Key == FName(*Field.Kind) ? &Entry->Value : nullptr;
            if (!MatchesKind(Property, Field.Kind) ||
                (!Bits && !Property->ImportText_InContainer(*Field.DefaultValue, Object, Object, PPF_None)))
            {
                Error = FString::Printf(TEXT("Failed to initialize %s.%s"), *Spec.NativeName, *Field.Name.ToString());
                return false;
            }
            if (Bits)
            {
                if (const auto* Bool = CastField<FBoolProperty>(Property))
                    Bool->SetPropertyValue_InContainer(Object, *Bits != 0);
                else
                    Property->SetSingleValue_InContainer(Object, Bits, 0);
            }
        }
        CastChecked<AUnrealNetDynamicActor>(Object)->Configure(Spec);
    }
    // The managed descriptor is installed after Blueprint compilation has cached the native CDO differences.
    CastChecked<UBlueprintGeneratedClass>(Class)->UpdateCustomPropertyListForPostConstruction();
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
        Blueprint.Reset(FKismetEditorUtilities::CreateBlueprint(AUnrealNetDynamicActor::StaticClass(), Outer,
                                                                UniqueName, BPTYPE_Normal));
        if (!GetClass())
        {
            Blueprint.Reset();
            Error = TEXT("Failed to create editor Blueprint for ") + Spec.ManagedName;
            return false;
        }
        Blueprint->SetFlags(RF_Transient);
        Blueprint->ClearFlags(RF_Standalone);
    }

    Pending = MakeUnique<FUnrealNetDynamicUpdate>();
    Pending->Candidate = Spec;
    Pending->OriginalVariables = Blueprint->NewVariables;
    Pending->OriginalInstances = CaptureInstances(GetClass(), Active);
    return ApplyLayout(Blueprint.Get(), Spec, Pending->OriginalVariables, Pending->OriginalInstances, Error);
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
        !ApplyLayout(Blueprint.Get(), Active, Pending->OriginalVariables, Pending->OriginalInstances, Error))
        return false;
    Pending.Reset();
    return true;
}
