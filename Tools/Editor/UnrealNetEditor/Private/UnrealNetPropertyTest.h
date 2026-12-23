#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"

class AActor;
class UBlueprint;

namespace UnrealNetPropertyTest
{
bool ExtendSource(FString& Source);
bool SetOverrides(UBlueprint* Child, AActor* BaseActor, AActor* ChildActor, FString& Error);
bool Verify(AActor* BaseActor, AActor* ChildActor, int32 Step, FString& Error);
} // namespace UnrealNetPropertyTest

#endif
