#pragma once

#include "CoreMinimal.h"
#include "Engine/Blueprint.h"
#include "UObject/StrongObjectPtr.h"
#include "UnrealNetClassSpec.h"

struct FUnrealNetDynamicUpdate;

class FUnrealNetDynamicClass
{
  public:
    FUnrealNetDynamicClass();
    ~FUnrealNetDynamicClass();
    void Attach(UBlueprint* Asset, const FUnrealNetClassSpec& Previous);
    UBlueprint* GetBlueprint() const;
    bool EnsureClass(const FUnrealNetClassSpec& Spec, FString& Error);
    bool Update(const FUnrealNetClassSpec& Spec, FString& Error);
    void Commit();
    bool Rollback(FString& Error);
    UClass* GetClass() const;

  private:
    TStrongObjectPtr<UBlueprint> Blueprint;
    FUnrealNetClassSpec Active;
    TUniquePtr<FUnrealNetDynamicUpdate> Pending;
};
