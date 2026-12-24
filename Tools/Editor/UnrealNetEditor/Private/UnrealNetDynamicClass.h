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
    bool PrepareUpdate(const FUnrealNetClassSpec& Spec, FString& Error);
    bool ApplyUpdate(FString& Error);
    bool Update(const FUnrealNetClassSpec& Spec, FString& Error)
    {
        return PrepareUpdate(Spec, Error) && ApplyUpdate(Error);
    }
    void Commit();
    bool Rollback(FString& Error);
    UClass* GetClass() const;

  private:
    TStrongObjectPtr<UBlueprint> Blueprint;
    FUnrealNetClassSpec Active;
    TUniquePtr<FUnrealNetDynamicUpdate> Pending;
};
