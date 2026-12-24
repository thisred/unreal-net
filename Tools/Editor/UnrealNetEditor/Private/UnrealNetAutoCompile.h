#pragma once

#include "CoreMinimal.h"

namespace UnrealNetAutoCompile
{
void Initialize();
void Shutdown();
void Toggle();
bool IsEnabled();
void Acknowledge();
void AcknowledgeActor(const FString& ActorName);

#if WITH_DEV_AUTOMATION_TESTS
void SetEnabledForTests(bool bEnabled);
int32 GetLaunchCountForTests();
#endif
} // namespace UnrealNetAutoCompile
