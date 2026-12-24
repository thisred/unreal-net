#pragma once
#include "CoreMinimal.h"

class UBlueprint;

struct FUnrealNetFieldSpec
{
    FName Name;
    FString Kind;
    FString DefaultValue;
    bool bLive = false;

    bool operator==(const FUnrealNetFieldSpec&) const = default;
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

    bool operator==(const FUnrealNetStructSpec&) const = default;
};

struct FUnrealNetComponentSpec
{
    FName Name;
    FString Type;
    FName Parent;
    bool bRoot = false;
    bool bScene = false;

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
    PlayerController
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
    TArray<FUnrealNetComponentSpec> Components = {};
    int32 InheritedComponentCount = 0;
    EUnrealNetActorBase ActorBase = EUnrealNetActorBase::Actor;
    bool bDefaultPlayer = false;

    bool HasExplicitRoot() const { return !Components.IsEmpty() && Components[0].bRoot; }

    static FString ReferenceName(const FString& Type, bool bFunction);
    bool IsReference(const FString& Type, bool bFunction) const;
    UClass* NativeRoot() const;
    UClass* ParentClass() const;
    FUnrealNetClassSpec Declared() const;
    bool IsObject() const { return Kind == EUnrealNetClassKind::Object; }
    bool IsComponent() const
    {
        return Kind == EUnrealNetClassKind::ActorComponent || Kind == EUnrealNetClassKind::SceneComponent;
    }
};
