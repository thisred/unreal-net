#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"

class AActor;
class UBlueprint;

namespace UnrealNetPropertyTest
{
bool ExtendSource(FString& Source);
bool AddStackEvent(UClass* Parent, UBlueprint* Child, FString& Error);
bool SetOverrides(UBlueprint* Child, AActor* BaseActor, AActor* ChildActor, FString& Error);
bool Verify(AActor* BaseActor, AActor* ChildActor, int32 Step, bool bMigrated, FString& Error);
} // namespace UnrealNetPropertyTest

#endif
