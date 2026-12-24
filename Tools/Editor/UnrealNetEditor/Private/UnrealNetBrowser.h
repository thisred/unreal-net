#pragma once

#include "CoreMinimal.h"

namespace UnrealNetBrowser
{
struct FLocation
{
    FString File;
    int32 Line = 0;
    int32 Column = 1;
};

struct FDiagnostic
{
    FLocation Location;
    FString Message;
};

struct FType
{
    FString Name;
    FString Kind;
    FLocation Location;
    TArray<FString> Dependencies;
    TArray<FString> ReferencedBy;
};

struct FIndex
{
    TMap<FString, TSharedPtr<FType>> Types;
    bool Load();
    TArray<FString> Affected(const FString& Name) const;
};

void Open();
void Shutdown();
void Refresh();
void Report(const FString& Output);
const TArray<FDiagnostic>& Diagnostics();
} // namespace UnrealNetBrowser
