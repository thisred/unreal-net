#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"

class UBlueprint;

namespace UnrealNetFunctionTest
{
bool AddOverrides(UClass* Parent, UBlueprint* Child, FString& Error);
bool AddRulePicker(UClass* Parent, UBlueprint* Child, FString& Error);
bool AddComponentPicker(UClass* Parent, UBlueprint* Child, FString& Error);
bool Verify(UObject* Base, UObject* Child, int32 Revision, FString& Error);
} // namespace UnrealNetFunctionTest

#endif
