#pragma once
#include "CoreMinimal.h"

struct FEdGraphPinType;
class UEdGraph;
class UK2Node_FunctionEntry;
struct FUnrealNetFunctionSpec;

namespace UnrealNetFrames
{
UClass* ReferenceClass(const FString& Name);
bool PinType(const FString& Name, bool bRef, FEdGraphPinType& Out);
bool Build(UEdGraph& Graph, UClass* Parent, UK2Node_FunctionEntry* Entry, const FUnrealNetFunctionSpec& Fn);
}
