#pragma once

#include "CoreMinimal.h"

class UBlueprint;
struct FUnrealNetClassSpec;

namespace UnrealNetFunctions
{
bool Sync(UBlueprint* Blueprint, const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next, FString& Error);
}
