#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"

class AActor;
class UBlueprint;

namespace UnrealNetSignalTest
{
bool AddBindings(UClass* Parent, UBlueprint* Child, FString& Error);
bool CheckTier(const UEnum* Type, bool bMigrated);
bool Verify(AActor* BaseActor, AActor* ChildActor, int32 Revision, bool bMigrated, FString& Error);
} // namespace UnrealNetSignalTest

#endif
