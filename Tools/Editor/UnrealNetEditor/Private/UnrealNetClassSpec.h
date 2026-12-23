#pragma once
#include "CoreMinimal.h"

struct FUnrealNetFieldSpec
{
    FName Name;
    FString Kind;
    FString DefaultValue;
    bool bLive = false;
};

struct FUnrealNetFunctionSpec
{
    FName Name;
    FString Kind;
    FName Argument;
    bool bReturnsInt = false;
};

struct FUnrealNetClassSpec
{
    FString ManagedName;
    FString NativeName;
    uint64 Schema = 0;
    TArray<FUnrealNetFieldSpec> Fields;
    FString Description = {};
    TArray<FUnrealNetFunctionSpec> Functions = {};
};
