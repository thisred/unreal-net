#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"

class AActor;
class UBlueprint;

namespace UnrealNetSignalTest
{
bool AddBindings(UClass* Parent, UBlueprint* Child, FString& Error);
bool Verify(AActor* BaseActor, AActor* ChildActor, int32 Revision, FString& Error);
} // namespace UnrealNetSignalTest

#endif
