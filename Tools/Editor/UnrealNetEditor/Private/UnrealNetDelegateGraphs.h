#pragma once

#include "CoreMinimal.h"

class UBlueprint;
class UEdGraph;
class UK2Node_FunctionEntry;
struct FUnrealNetClassSpec;
struct FUnrealNetFunctionSpec;

namespace UnrealNetDelegates
{
bool ValidateNames(UBlueprint* Blueprint, const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next,
                   FString& Error);
bool Build(UBlueprint& Blueprint, UK2Node_FunctionEntry* Entry, const FUnrealNetFunctionSpec& Fn);
bool OwnsVariable(const UBlueprint& Blueprint, const UEdGraph& Graph);
void RemoveVariable(UBlueprint& Blueprint, const UEdGraph& Graph);
} // namespace UnrealNetDelegates
