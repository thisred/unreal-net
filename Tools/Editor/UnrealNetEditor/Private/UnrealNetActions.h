#pragma once

#include "CoreMinimal.h"

class FUnrealNetActions
{
  public:
    static bool Start(const FString& Command, const FString& ActorName = FString());
    static bool IsBusy();
    static bool Succeeded();
};
