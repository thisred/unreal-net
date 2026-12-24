#include "UnrealNetDefaultComponents.h"

#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Actor.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetReflection.h"

namespace UnrealNetDefaults
{
bool Read(const FJsonObject& Item, FUnrealNetClassSpec& Spec, TSet<FName>& Names, FString& Error)
{
    if (!Item.HasField(TEXT("defaultComponents")))
        return true;
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (Spec.Kind != EUnrealNetClassKind::Actor || !Item.TryGetArrayField(TEXT("defaultComponents"), Rows) ||
        Rows->IsEmpty())
    {
        Error = TEXT("Invalid default component list on ") + Spec.ManagedName;
        return false;
    }
    TSet<FName> Parents;
    for (const auto& Row : *Rows)
    {
        const auto& Data = Row->AsObject();
        FString Name, Parent;
        FUnrealNetComponentSpec Part;
        if (!Data || !Data->TryGetStringField(TEXT("name"), Name) || Name.Len() >= NAME_SIZE - 64 ||
            !Data->TryGetStringField(TEXT("type"), Part.Type) || Part.Type.Len() < 2 ||
            Part.Type[0] != 'U' || Part.Type.Len() >= NAME_SIZE - 64 ||
            !Data->TryGetStringField(TEXT("parent"), Parent) || Parent.Len() >= NAME_SIZE - 64 ||
            !Data->TryGetBoolField(TEXT("root"), Part.bRoot) || !Data->TryGetBoolField(TEXT("scene"), Part.bScene))
        {
            Error = TEXT("Invalid default component on ") + Spec.ManagedName;
            return false;
        }
        Part.Name = FName(*Name);
        Part.Parent = FName(*Parent);
        // The exporter emits the root first, then parents before children, including inherited slots.
        if (Part.Name.IsNone() || Names.Contains(Part.Name) || Part.Name == TEXT("OrbitRoot") ||
            Part.Name == TEXT("OrbitActorBridge") || Part.Name == USceneComponent::GetDefaultSceneRootVariableName() ||
            Spec.NativeRoot()->FindPropertyByName(Part.Name) || Spec.NativeRoot()->FindFunctionByName(Part.Name) ||
            (Part.bRoot && (!Part.bScene || !Spec.Components.IsEmpty() || !Parent.IsEmpty() ||
                            Spec.ActorBase != EUnrealNetActorBase::Actor)) ||
            (!Parent.IsEmpty() && (!Part.bScene || !Parents.Contains(Part.Parent))))
        {
            Error = TEXT("Conflicting component or invalid attachment: ") + Spec.ManagedName + TEXT(".") + Name;
            return false;
        }
        if (Part.bScene)
            Parents.Add(Part.Name);
        Names.Add(Part.Name);
        Spec.Components.Add(MoveTemp(Part));
    }
    return true;
}

bool Validate(UBlueprint* Asset, const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next, FString& Error)
{
    if (Previous.Components.IsEmpty() && Next.Components.IsEmpty())
        return true;
    USimpleConstructionScript* Tree = Asset->SimpleConstructionScript;
    if (!Tree)
    {
        Error = TEXT("Missing Blueprint construction script on ") + Asset->GetPathName();
        return false;
    }
    for (const USCS_Node* Node : Tree->GetAllNodes())
    {
        if (Node != Tree->GetDefaultSceneRootNode() &&
            !Previous.Components.ContainsByPredicate([Node](const auto& Part) { return Part.Name == Node->GetVariableName(); }))
        {
            Error = TEXT("Put custom components on the derived Blueprint, not ") + Asset->GetPathName();
            return false;
        }
    }
    // Keep inherited component overrides and Blueprint pins valid. An existing component
    // may move to another parent, but it may not disappear or silently change its class.
    for (const auto& Old : Previous.Components)
    {
        if (!Tree->FindSCSNode(Old.Name) || !Next.Components.ContainsByPredicate([&Old](const auto& Part)
            { return Part.Name == Old.Name && Part.Type == Old.Type && Part.bRoot == Old.bRoot; }))
        {
            Error = TEXT("Cannot remove or replace a published default component: ") + Next.ManagedName +
                    TEXT(".") + Old.Name.ToString();
            return false;
        }
    }
    return true;
}

static UClass* ComponentClass(const FUnrealNetClassSpec& Spec, const FUnrealNetComponentSpec& Part)
{
    if (const FString* Managed = Spec.References.Find(Part.Type))
        return FUnrealNetReflection::Find(*Managed);
    return FindObject<UClass>(nullptr, *(TEXT("/Script/Engine.") + Part.Type.RightChop(1)));
}

static USCS_Node* FindInherited(UClass* Parent, FName Name)
{
    for (auto* Class = Cast<UBlueprintGeneratedClass>(Parent); Class;
         Class = Cast<UBlueprintGeneratedClass>(Class->GetSuperClass()))
        if (Class->SimpleConstructionScript)
            if (USCS_Node* Node = Class->SimpleConstructionScript->FindSCSNode(Name))
                return Node;
    return nullptr;
}

bool Sync(UBlueprint* Asset, const FUnrealNetClassSpec& Spec, FString& Error)
{
    USimpleConstructionScript* Tree = Asset->SimpleConstructionScript;
    if (!Tree)
        return Spec.Components.IsEmpty();
    const auto Local = MakeArrayView(Spec.Components).RightChop(Spec.InheritedComponentCount);
    TMap<FName, USCS_Node*> Nodes;
    TArray<USCS_Node*> Old;
    for (USCS_Node* Node : Tree->GetAllNodes())
    {
        if (Node == Tree->GetDefaultSceneRootNode())
            continue;
        Nodes.Add(Node->GetVariableName(), Node);
        Old.Add(Node);
    }
    // Resolve everything before detaching nodes. A new template inherits the component
    // CDO, while existing templates retain their GUID, edits and override records.
    for (const auto& Part : Local)
    {
        UClass* Class = ComponentClass(Spec, Part);
        USCS_Node*& Node = Nodes.FindOrAdd(Part.Name);
        if (!Class || !Class->IsChildOf<UActorComponent>() || Class->IsChildOf<USceneComponent>() != Part.bScene ||
            Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
            (Node && (Node->ComponentClass != Class || !IsValid(Node->ComponentTemplate) ||
                      Node->ComponentTemplate->GetClass() != Class)))
        {
            Error = TEXT("Invalid component template for ") + Spec.ManagedName + TEXT(".") + Part.Name.ToString();
            return false;
        }
        if (!Node)
        {
            Node = Tree->CreateNode(Class, Part.Name);
            if (!Node || Node->GetVariableName() != Part.Name)
            {
                Error = TEXT("Component name already used by Blueprint: ") + Part.Name.ToString();
                return false;
            }
        }
    }
    // Remove descendants first. RemoveNode also clears native/inherited parent names.
    for (int32 Index = Old.Num() - 1; Index >= 0; --Index)
        Tree->RemoveNode(Old[Index], false);
    for (const auto& Part : Local)
    {
        USCS_Node* Node = Nodes.FindChecked(Part.Name);
        if (Part.bScene && !Part.bRoot)
        {
            const FName Parent = Part.Parent.IsNone() && Spec.HasExplicitRoot() ? Spec.Components[0].Name : Part.Parent;
            if (Parent.IsNone())
            {
                const auto* Root = Spec.NativeRoot()->GetDefaultObject<AActor>()->GetRootComponent();
                if (!Root)
                {
                    Error = TEXT("Missing native root on ") + Spec.ManagedName;
                    return false;
                }
                Node->SetParent(Root);
            }
            else if (USCS_Node* LocalParent = Nodes.FindRef(Parent))
            {
                LocalParent->AddChildNode(Node);
                continue;
            }
            else if (USCS_Node* Inherited = FindInherited(Asset->ParentClass, Parent))
                Node->SetParent(Inherited);
            else
            {
                Error = TEXT("Missing inherited attachment on ") + Spec.ManagedName + TEXT(".") + Parent.ToString();
                return false;
            }
        }
        Tree->AddNode(Node);
    }
    Tree->ValidateSceneRootNodes();
    return true;
}
}
