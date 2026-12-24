#pragma once
#include "CoreMinimal.h"

class FUnrealNetReflection
{
  public:
    static void Initialize();
    static void Shutdown();
    static UClass* Find(const FString& ManagedName);
    static UClass* ResolveReference(const FString& Type);
    static UClass* ResolveWeakTarget(const FString& Type);
    static UClass* ResolveClassConstraint(const FString& Type);
    static bool MatchesClassConstraint(const FProperty* Property, const FString& Type);
    static FString ManagedRoot();
    static bool Publish(const FString& Candidate, FString& Error);
    static bool Preview(const FString& ActorName, FString& Error);
    static UClass* Persist(const FString& ClassName, FString& Error);
};
