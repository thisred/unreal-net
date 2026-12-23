#pragma once
#include "CoreMinimal.h"

struct FUnrealNetFieldSpec
{
    FName Name;
    FString Kind;
    FString DefaultValue;
    bool bLive = false;
};

struct FUnrealNetClassSpec
{
    FString ManagedName;
    FString NativeName;
    uint64 Schema = 0;
    TArray<FUnrealNetFieldSpec> Fields;
    FString Description = {};
};
