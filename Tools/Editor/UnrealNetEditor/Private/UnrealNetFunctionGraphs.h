#pragma once

#include "CoreMinimal.h"

class UBlueprint;
struct FUnrealNetClassSpec;
struct FUnrealNetFunctionSpec;

namespace UnrealNetFunctions
{
bool CanMigrate(const FUnrealNetFunctionSpec& Old, const FUnrealNetFunctionSpec& Next);
bool Sync(UBlueprint* Blueprint, const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next, FString& Error);
}
