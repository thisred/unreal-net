#pragma once

#include "CoreMinimal.h"

class FUnrealNetAssetWrites;
class UEnum;
struct FUnrealNetClassSpec;

namespace UnrealNetEnums
{
UEnum* Find(const FString& Name);
bool Ensure(const FUnrealNetClassSpec& Spec, bool bPersistent, FUnrealNetAssetWrites& Writes, FString& Error);
void Reset();
} // namespace UnrealNetEnums
