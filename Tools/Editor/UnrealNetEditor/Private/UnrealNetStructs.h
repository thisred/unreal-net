#pragma once

#include "CoreMinimal.h"

class FUnrealNetAssetWrites;
class UScriptStruct;
struct FUnrealNetClassSpec;

namespace UnrealNetStructs
{
UScriptStruct* Find(const FString& Name);
bool Ensure(const FUnrealNetClassSpec& Spec, bool bPersistent, FUnrealNetAssetWrites& Writes, FString& Error);
void Reset();
} // namespace UnrealNetStructs
