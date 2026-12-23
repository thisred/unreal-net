#pragma once

class UEdGraph;
class UK2Node_FunctionEntry;
struct FUnrealNetFunctionSpec;

namespace UnrealNetFrames
{
bool Build(UEdGraph& Graph, UK2Node_FunctionEntry* Entry, const FUnrealNetFunctionSpec& Fn);
}
