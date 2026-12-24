#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UBlueprint;
struct FUnrealNetClassSpec;

namespace UnrealNetDefaults
{
bool Read(const FJsonObject& Item, FUnrealNetClassSpec& Spec, TSet<FName>& Names, FString& Error);
bool Validate(UBlueprint* Asset, const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next, FString& Error);
bool Sync(UBlueprint* Asset, const FUnrealNetClassSpec& Spec, FString& Error);
}
