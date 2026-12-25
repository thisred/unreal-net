#pragma once
#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "UObject/Script.h"
#include "UnrealNetPlayerDefaults.h"

class UBlueprint;

struct FUnrealNetFieldSpec
{
    FName Name;
    FString Kind;
    FString DefaultValue;
    bool bLive = false;
    FString Category = TEXT("C#");
    FString EditCondition = {};
    FString ToolTip = {};
    FString ClampMin = {};
    FString ClampMax = {};
    bool bVisibleInstanceOnly = false;
    FName FormerName = NAME_None;
    bool bReplicated = false;
    bool bBlueprintReadOnly = false;
    FName RepNotify = NAME_None;
    ELifetimeCondition Condition = COND_None;

    // A child's inherited prefix must mirror its declaring class, including text casing.
    bool operator==(const FUnrealNetFieldSpec& Other) const
    {
        return Name.IsEqual(Other.Name, ENameCase::CaseSensitive) && bLive == Other.bLive &&
               bVisibleInstanceOnly == Other.bVisibleInstanceOnly &&
               bReplicated == Other.bReplicated && Condition == Other.Condition && bBlueprintReadOnly == Other.bBlueprintReadOnly &&
               RepNotify.IsEqual(Other.RepNotify, ENameCase::CaseSensitive) &&
               FormerName.IsEqual(Other.FormerName, ENameCase::CaseSensitive) &&
               Kind.Equals(Other.Kind, ESearchCase::CaseSensitive) &&
               DefaultValue.Equals(Other.DefaultValue, ESearchCase::CaseSensitive) &&
               Category.Equals(Other.Category, ESearchCase::CaseSensitive) &&
               EditCondition.Equals(Other.EditCondition, ESearchCase::CaseSensitive) &&
               ToolTip.Equals(Other.ToolTip, ESearchCase::CaseSensitive) &&
               ClampMin.Equals(Other.ClampMin, ESearchCase::CaseSensitive) &&
               ClampMax.Equals(Other.ClampMax, ESearchCase::CaseSensitive);
    }
};

struct FUnrealNetParameterSpec
{
    FName Name;
    FString Type;
    FString Direction;

    bool operator==(const FUnrealNetParameterSpec&) const = default;
};

struct FUnrealNetFunctionSpec
{
    FName Name;
    FString Kind;
    FName Argument;
    bool bReturnsInt = false;
    FString Result = {};
    TArray<FUnrealNetParameterSpec> Parameters = {};
    bool bReliable = false;

    EFunctionFlags NetFlags() const
    {
        EFunctionFlags Flags = FUNC_Net;
        if (Kind == TEXT("Server"))
            Flags |= FUNC_NetServer;
        else if (Kind == TEXT("Client"))
            Flags |= FUNC_NetClient;
        else if (Kind == TEXT("NetMulticast"))
            Flags |= FUNC_NetMulticast;
        else
            return FUNC_None;
        return bReliable ? Flags | FUNC_NetReliable : Flags;
    }

    bool operator==(const FUnrealNetFunctionSpec&) const = default;
};

struct FUnrealNetEnumSpec
{
    FString Name;
    TArray<TPair<FString, uint8>> Entries;

    bool operator==(const FUnrealNetEnumSpec&) const = default;
};

struct FUnrealNetStructSpec
{
    FString Name;
    TArray<TPair<FString, FString>> Fields;
    FString DisplayName = {};
    TMap<FString, FString> FormerNames = {};

    bool operator==(const FUnrealNetStructSpec& Other) const
    {
        if (!Name.Equals(Other.Name, ESearchCase::CaseSensitive) ||
            !DisplayName.Equals(Other.DisplayName, ESearchCase::CaseSensitive) ||
            Fields.Num() != Other.Fields.Num() || FormerNames.Num() != Other.FormerNames.Num())
            return false;
        for (int32 Index = 0; Index < Fields.Num(); ++Index)
        {
            const auto& Field = Fields[Index];
            if (!Field.Key.Equals(Other.Fields[Index].Key, ESearchCase::CaseSensitive) ||
                !Field.Value.Equals(Other.Fields[Index].Value, ESearchCase::CaseSensitive) ||
                !FormerNames.FindRef(Field.Key).Equals(Other.FormerNames.FindRef(Field.Key), ESearchCase::CaseSensitive))
                return false;
        }
        return true;
    }
};

struct FUnrealNetComponentSpec
{
    FName Name;
    FString Type;
    FName Parent;
    bool bRoot = false;
    bool bScene = false;
    TOptional<UnrealNetDefaults::FCameraSettings> CameraDefaults = {};

    bool operator==(const FUnrealNetComponentSpec&) const = default;
};

enum class EUnrealNetClassKind : uint8
{
    Actor,
    ActorComponent,
    SceneComponent,
    Object
};

enum class EUnrealNetActorBase : uint8
{
    Actor,
    Pawn,
    Character,
    PlayerController,
    CameraActor,
    StaticMeshActor
};

struct FUnrealNetActorClassSpec
{
    FName Name;
    FString BaseType;

    bool operator==(const FUnrealNetActorClassSpec& Other) const
    {
        return Name.IsEqual(Other.Name, ENameCase::CaseSensitive) && BaseType.Equals(Other.BaseType, ESearchCase::CaseSensitive);
    }
};

struct FUnrealNetInterfaceSpec
{
    FString Name;
    FString Schema;
    TArray<FName> Methods;
    bool operator==(const FUnrealNetInterfaceSpec&) const = default;
};

struct FUnrealNetClassSpec
{
    FString ManagedName;
    FString NativeName;
    uint64 Schema = 0;
    TArray<FUnrealNetFieldSpec> Fields;
    FString Description = {};
    TArray<FUnrealNetFunctionSpec> Functions = {};
    TArray<FUnrealNetEnumSpec> Enums = {};
    TArray<FUnrealNetStructSpec> Structs = {};
    EUnrealNetClassKind Kind = EUnrealNetClassKind::Actor;
    FString ManagedParent = {};
    bool bAbstract = false;
    int32 InheritedFieldCount = 0;
    int32 InheritedFunctionCount = 0;
    TWeakObjectPtr<UBlueprint> ParentBlueprint = {};
    // Keyed by the exported C++ class token, with the CLR identity as the value.
    TMap<FString, FString> References = {};
    // A UHT class is already registered. It must never become a generated Blueprint dependency.
    TMap<FString, FString> NativeReferences = {};
    TArray<FUnrealNetComponentSpec> Components = {};
    int32 InheritedComponentCount = 0;
    TArray<FUnrealNetActorClassSpec> ActorClasses = {};
    int32 InheritedActorClassCount = 0;
    TArray<FUnrealNetInterfaceSpec> Interfaces = {};
    TArray<FUnrealNetFieldSpec> DeclaredVariables() const;
    EUnrealNetActorBase ActorBase = EUnrealNetActorBase::Actor;
    bool bDefaultPlayer = false;
    bool bManagedDamage = false;
    FName RootName = NAME_None;
    TArray<FName> ActorTags = {};
    ETickingGroup TickGroup = TG_MAX; // Inherit the independent actor and bridge defaults.
    TOptional<UnrealNetDefaults::FCharacterSettings> CharacterDefaults = {};
    FString EditorPreview = {};
    FName PreviewLightScale = NAME_None;

    bool HasExplicitRoot() const { return !Components.IsEmpty() && Components[0].bRoot; }
    bool HasNamedRoot() const { return !RootName.IsNone() && RootName != TEXT("OrbitRoot"); }
    bool HasConstructionNodes() const { return !Components.IsEmpty() || HasNamedRoot(); }
    bool HasActorSettings() const { return !ActorTags.IsEmpty() || TickGroup != TG_MAX; }
    bool HasNetworking() const
    {
        return Fields.ContainsByPredicate([](const auto& Field) { return Field.bReplicated; }) ||
               Functions.ContainsByPredicate([](const auto& Method) { return Method.NetFlags() != FUNC_None; });
    }
    bool HasPlayerSettings() const
    {
        return CharacterDefaults.IsSet() ||
               Components.ContainsByPredicate([](const auto& Part) { return Part.CameraDefaults.IsSet(); });
    }

    static FString ReferenceName(const FString& Type, bool bFunction);
    static FString WeakTarget(const FString& Type);
    static FString ClassConstraint(const FString& Type);
    bool IsReference(const FString& Type, bool bFunction) const;
    UClass* NativeRoot() const;
    UClass* ParentClass() const;
    bool MatchesPropertyMetadata(const UBlueprint& Asset) const;
    FUnrealNetClassSpec Declared() const;
    bool IsObject() const { return Kind == EUnrealNetClassKind::Object; }
    bool IsComponent() const
    {
        return Kind == EUnrealNetClassKind::ActorComponent || Kind == EUnrealNetClassKind::SceneComponent;
    }
};
