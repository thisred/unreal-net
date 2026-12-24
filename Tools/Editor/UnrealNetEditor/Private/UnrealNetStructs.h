#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPath.h"

class FUnrealNetAssetWrites;
class FProperty;
class UScriptStruct;
struct FUnrealNetClassSpec;

namespace UnrealNetStructs
{
FString ElementName(const FString& Type);
UScriptStruct* BuiltinType(const FString& Name);
UScriptStruct* Find(const FString& Name);
bool Validate(const FUnrealNetClassSpec& Spec, FString& Error);
bool ValidateRenames(const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next, FString& Error);
bool PrepareChanges(const FUnrealNetClassSpec& Previous, const FUnrealNetClassSpec& Next,
                    FUnrealNetAssetWrites& Writes, FString& Error);
bool MatchesProperty(const FProperty* Property, const FString& Type);
void RefreshPreviewReferences(const FSoftObjectPath& Previous, UObject* Asset);
bool Ensure(const FUnrealNetClassSpec& Spec, bool bPersistent, FUnrealNetAssetWrites& Writes, FString& Error);
void Reset();
} // namespace UnrealNetStructs
