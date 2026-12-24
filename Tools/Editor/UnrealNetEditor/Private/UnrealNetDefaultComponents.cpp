#include "UnrealNetDefaultComponents.h"

#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Actor.h"
#include "Internationalization/TextChar.h"
#include "OrbitScriptComponent.h"
#include "UnrealNetClassSpec.h"
#include "UnrealNetReflection.h"

namespace UnrealNetDefaults
{
namespace
{
bool ReadActorDefaults(const FJsonObject& Item, FUnrealNetClassSpec& Spec, TSet<FName>& Names)
{
    const TSharedPtr<FJsonObject>* Data;
    const TArray<TSharedPtr<FJsonValue>>* Tags;
    FString Root, Group;
    if (Spec.Kind != EUnrealNetClassKind::Actor || !Item.TryGetObjectField(TEXT("actorDefaults"), Data) ||
        !(*Data)->HasTypedField<EJson::String>(TEXT("rootName")) || !(*Data)->TryGetStringField(TEXT("rootName"), Root) ||
        !(*Data)->TryGetStringField(TEXT("tickGroup"), Group) || !(*Data)->TryGetArrayField(TEXT("tags"), Tags))
        return false;
    if (!Root.IsEmpty())
    {
        if (Spec.ActorBase != EUnrealNetActorBase::Actor || Root.Len() >= NAME_SIZE - 64 || FChar::IsDigit(Root[0]))
            return false;
        for (TCHAR Ch : Root)
            if (Ch > 127 || (!FChar::IsAlnum(Ch) && Ch != TEXT('_')))
                return false;
        Spec.RootName = FName(*Root);
        if (Spec.RootName.IsNone() || Spec.RootName == TEXT("OrbitActorBridge") ||
            Spec.RootName == USceneComponent::GetDefaultSceneRootVariableName() ||
            Spec.NativeRoot()->FindPropertyByName(Spec.RootName) || Spec.NativeRoot()->FindFunctionByName(Spec.RootName))
            return false;
        Names.Add(Spec.RootName);
    }
    for (const auto& Value : *Tags)
    {
        FString Tag;
        if (Value->Type != EJson::String || !Value->TryGetString(Tag) || Tag.IsEmpty() || Tag.Len() >= NAME_SIZE)
            return false;
        for (TCHAR Ch : Tag)
            if (!FTextChar::IsAlnum(Ch) && Ch != TEXT('_') && Ch != TEXT('-') && Ch != TEXT('.'))
                return false;
        const FName Name(*Tag);
        if (Name.IsNone() || Spec.ActorTags.Contains(Name))
            return false;
        Spec.ActorTags.Add(Name);
    }
    if (Group.Equals(TEXT("PrePhysics"), ESearchCase::CaseSensitive))
        Spec.TickGroup = TG_PrePhysics;
    else if (Group.Equals(TEXT("DuringPhysics"), ESearchCase::CaseSensitive))
        Spec.TickGroup = TG_DuringPhysics;
    else if (Group.Equals(TEXT("PostPhysics"), ESearchCase::CaseSensitive))
        Spec.TickGroup = TG_PostPhysics;
    else if (Group.Equals(TEXT("PostUpdateWork"), ESearchCase::CaseSensitive))
        Spec.TickGroup = TG_PostUpdateWork;
    else if (!Group.Equals(TEXT("Inherit"), ESearchCase::CaseSensitive))
        return false;
    return true;
}

TArray<FUnrealNetComponentSpec> LocalNodes(const FUnrealNetClassSpec& Spec)
{
    // A named root is a construction node, never an extra managed component slot.
    TArray<FUnrealNetComponentSpec> Nodes;
    if (Spec.HasNamedRoot() && Spec.ManagedParent.IsEmpty())
        Nodes.Add({Spec.RootName, TEXT("USceneComponent"), NAME_None, true, true});
    Nodes.Append(MakeArrayView(Spec.Components).RightChop(Spec.InheritedComponentCount));
    return Nodes;
}

struct FActorBaseline
{
    TArray<FName> Tags;
    ETickingGroup ActorTick;
    ETickingGroup BridgeTick;
    UOrbitScriptComponent* Bridge;

    bool Resolve(AActor& Actor, const FUnrealNetClassSpec* Declared, FString& Error)
    {
        UClass* Base = Actor.HasAnyFlags(RF_ClassDefaultObject) ? Actor.GetClass()->GetSuperClass() : Actor.GetClass();
        AActor* Defaults = Base->GetDefaultObject<AActor>();
        const FName Name(TEXT("OrbitActorBridge"));
        Bridge = Cast<UOrbitScriptComponent>(Actor.GetDefaultSubobjectByName(Name));
        const auto* Template = Cast<UOrbitScriptComponent>(Defaults->GetDefaultSubobjectByName(Name));
        if (!IsValid(Bridge) || !IsValid(Template))
        {
            Error = TEXT("Missing C# actor script bridge on ") + Actor.GetPathName();
            return false;
        }
        Tags = Defaults->Tags;
        ActorTick = Defaults->PrimaryActorTick.TickGroup;
        BridgeTick = Template->PrimaryComponentTick.TickGroup;
        if (Declared)
        {
            for (FName Tag : Declared->ActorTags)
                Tags.AddUnique(Tag);
            if (Declared->TickGroup != TG_MAX)
                ActorTick = BridgeTick = Declared->TickGroup;
        }
        return true;
    }
};
} // namespace

bool FActorOverrides::Capture(AActor& Actor, const FUnrealNetClassSpec* Previous, FString& Error)
{
    FActorBaseline Old;
    if (!Old.Resolve(Actor, Previous, Error))
        return false;
    if (Actor.Tags != Old.Tags)
    {
        OriginalTags = Actor.Tags;
        InheritedTags = MoveTemp(Old.Tags);
    }
    if (Actor.PrimaryActorTick.TickGroup != Old.ActorTick)
        ActorTick = Actor.PrimaryActorTick.TickGroup;
    if (Old.Bridge->PrimaryComponentTick.TickGroup != Old.BridgeTick)
        BridgeTick = Old.Bridge->PrimaryComponentTick.TickGroup;
    return true;
}

bool FActorOverrides::Apply(AActor& Actor, const FUnrealNetClassSpec* Next, FString& Error) const
{
    FActorBaseline Updated;
    if (!Updated.Resolve(Actor, Next, Error))
        return false;
    if (!OriginalTags.IsEmpty() || !InheritedTags.IsEmpty())
    {
        if (Updated.Tags == InheritedTags)
            Updated.Tags = OriginalTags; // Preserve exact ordering on rollback.
        else
        {
            // Carry over both user-added tags and explicit removals of inherited tags.
            for (FName Tag : InheritedTags)
                if (!OriginalTags.Contains(Tag))
                    Updated.Tags.Remove(Tag);
            for (FName Tag : OriginalTags)
                if (!InheritedTags.Contains(Tag))
                    Updated.Tags.AddUnique(Tag);
        }
    }
    Actor.Tags = MoveTemp(Updated.Tags);
    Actor.SetTickGroup(ActorTick != TG_MAX ? ActorTick : Updated.ActorTick);
    Updated.Bridge->SetTickGroup(BridgeTick != TG_MAX ? BridgeTick : Updated.BridgeTick);
    return true;
}

bool Inherits(const FUnrealNetClassSpec& Spec, const FUnrealNetClassSpec& Parent)
{
    if (!InheritsCharacter(Spec, Parent) || !Spec.RootName.IsEqual(Parent.RootName, ENameCase::CaseSensitive) ||
        (Spec.TickGroup == TG_MAX && Parent.TickGroup != TG_MAX) || Spec.ActorTags.Num() < Parent.ActorTags.Num())
        return false;
    for (int32 Index = 0; Index < Parent.ActorTags.Num(); ++Index)
        if (!Spec.ActorTags[Index].IsEqual(Parent.ActorTags[Index], ENameCase::CaseSensitive))
            return false;
    return true;
}

bool Read(const FJsonObject& Item, FUnrealNetClassSpec& Spec, TSet<FName>& Names, FString& Error)
{
    if (Item.HasField(TEXT("characterDefaults")) && !ReadCharacter(Item, Spec))
    {
        Error = TEXT("Invalid C# character defaults on ") + Spec.ManagedName;
        return false;
    }
    if (Item.HasField(TEXT("actorDefaults")) && !ReadActorDefaults(Item, Spec, Names))
    {
        Error = TEXT("Invalid C# actor defaults on ") + Spec.ManagedName;
        return false;
    }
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
        if (Data->HasField(TEXT("cameraDefaults")) && !ReadCamera(*Data, Part))
        {
            Error = TEXT("Invalid C# camera defaults on ") + Spec.ManagedName + TEXT(".") + Name;
            return false;
        }
        // The exporter emits the root first, then parents before children, including inherited slots.
        if (Part.Name.IsNone() || Names.Contains(Part.Name) || Part.Name == TEXT("OrbitRoot") ||
            Part.Name == TEXT("OrbitActorBridge") || Part.Name == USceneComponent::GetDefaultSceneRootVariableName() ||
            Spec.NativeRoot()->FindPropertyByName(Part.Name) || Spec.NativeRoot()->FindFunctionByName(Part.Name) ||
            (Part.bRoot && (!Part.bScene || !Spec.Components.IsEmpty() || !Parent.IsEmpty() ||
                            Spec.ActorBase != EUnrealNetActorBase::Actor || !Spec.RootName.IsNone())) ||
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
    if (!Previous.HasConstructionNodes() && !Next.HasConstructionNodes())
        return true;
    USimpleConstructionScript* Tree = Asset->SimpleConstructionScript;
    if (!Tree)
    {
        Error = TEXT("Missing Blueprint construction script on ") + Asset->GetPathName();
        return false;
    }
    const auto Original = LocalNodes(Previous);
    const auto Updated = LocalNodes(Next);
    for (const USCS_Node* Node : Tree->GetAllNodes())
    {
        if (Node != Tree->GetDefaultSceneRootNode() &&
            !Original.ContainsByPredicate([Node](const auto& Part) { return Part.Name == Node->GetVariableName(); }))
        {
            Error = TEXT("Put custom components on the derived Blueprint, not ") + Asset->GetPathName();
            return false;
        }
    }
    // Keep inherited component overrides and Blueprint pins valid. An existing component
    // may move to another parent, but it may not disappear or silently change its class.
    for (const auto& Old : Original)
    {
        if (!Tree->FindSCSNode(Old.Name) || !Updated.ContainsByPredicate([&Old](const auto& Part)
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
    if (Spec.References.Contains(Part.Type) || Spec.NativeReferences.Contains(Part.Type))
        return FUnrealNetReflection::ResolveReference(Part.Type + TEXT("*"));
    return FindObject<UClass>(nullptr, *(TEXT("/Script/Engine.") + Part.Type.RightChop(1)));
}

USCS_Node* FindInherited(UClass* Parent, FName Name)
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
        return !Spec.HasConstructionNodes();
    const auto Local = LocalNodes(Spec);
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
            FName Parent = Part.Parent;
            if (Parent.IsNone() && Spec.HasExplicitRoot())
                Parent = Spec.Components[0].Name;
            else if (Parent.IsNone() && Spec.HasNamedRoot())
                Parent = Spec.RootName;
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
