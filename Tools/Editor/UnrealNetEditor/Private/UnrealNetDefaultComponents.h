#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"

class AActor;
class FJsonObject;
class UBlueprint;
class USCS_Node;
struct FUnrealNetClassSpec;

namespace UnrealNetDefaults
{
// A generated CDO inherits from its parent, ordinary instances from their CDO.
// Only differences from the previous defaults belong to the user.
struct FActorOverrides
{
    TArray<FName> OriginalTags;
    TArray<FName> InheritedTags;
    ETickingGroup ActorTick = TG_MAX;
    ETickingGroup BridgeTick = TG_MAX;

    bool Capture(AActor& Actor, const FUnrealNetClassSpec* Previous, FString& Error);
    bool Apply(AActor& Actor, const FUnrealNetClassSpec* Next, FString& Error) const;
};

bool Read(const FJsonObject& Item, FUnrealNetClassSpec& Spec, TSet<FName>& Names, FString& Error);
bool Inherits(const FUnrealNetClassSpec& Spec, const FUnrealNetClassSpec& Parent);
USCS_Node* FindInherited(UClass* Parent, FName Name);
bool Validate(UBlueprint* Asset, const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next, FString& Error);
bool Sync(UBlueprint* Asset, const FUnrealNetClassSpec& Spec, FString& Error);
}
