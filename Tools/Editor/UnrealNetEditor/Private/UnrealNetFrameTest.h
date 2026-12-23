#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"

class AActor;
class UBlueprint;

namespace UnrealNetFrameTest
{
bool AddOverrides(UClass* Parent, UBlueprint* Child, FString& Error);
bool Verify(AActor* BaseActor, AActor* ChildActor, int32 Revision, FString& Error);
} // namespace UnrealNetFrameTest

#endif
