#pragma once

#include "OrbitManagedActor.h"
#include "UnrealNetDynamicActor.generated.h"

struct FUnrealNetClassSpec;

UCLASS(Abstract, Blueprintable, BlueprintType)
class AUnrealNetDynamicActor : public AOrbitManagedActor
{
    GENERATED_BODY()

  public:
    void Configure(const FUnrealNetClassSpec& Spec);

  protected:
    virtual void PostInitializeComponents() override;
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const override;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) override;

  private:
    UPROPERTY()
    FString ManagedClassName;

    UPROPERTY()
    uint64 ManagedSchema = 0;

    UPROPERTY()
    TArray<FName> ManagedPropertySlots;
};
