#pragma once

#include "CoreMinimal.h"

enum class EUnrealNetCompileResult : uint8
{
    None,
    Compiled,
    MethodsUpdated,
    Unchanged,
    DllReplaced,
    Restored,
    StopPIE,
    Prepare,
    Cancelled,
    Failed
};

class FUnrealNetActions
{
  public:
    static bool Start(const FString& Command, const FString& ActorName = FString());
    static bool IsBusy();
    static bool Succeeded();
    static EUnrealNetCompileResult LastResult();
#if WITH_DEV_AUTOMATION_TESTS
    static void SetNextReplacementDecision(bool bAccept);
#endif
};
