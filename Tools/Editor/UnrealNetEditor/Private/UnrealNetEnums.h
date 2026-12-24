#pragma once

#include "CoreMinimal.h"

class FUnrealNetAssetWrites;
class UEnum;
struct FUnrealNetClassSpec;
struct FUnrealNetEnumSpec;

namespace UnrealNetEnums
{
UEnum* Find(const FString& Name);
bool Describe(const FUnrealNetEnumSpec& Spec, FString& Signature);
bool ValidateChanges(const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next, FString& Error);
bool PrepareChanges(const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next,
                    FUnrealNetAssetWrites& Writes, FString& Error);
bool Ensure(const FUnrealNetClassSpec& Spec, bool bPersistent, FUnrealNetAssetWrites& Writes, FString& Error);
void Reset();
} // namespace UnrealNetEnums
