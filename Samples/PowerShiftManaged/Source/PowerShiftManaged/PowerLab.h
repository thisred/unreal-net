#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PowerLab.generated.h"

UCLASS(Blueprintable)
class APowerLab : public AActor
{
    GENERATED_BODY()
  public:
    APowerLab();
    virtual void BeginPlay() override;
    virtual void OnConstruction(const FTransform &Transform) override;
    virtual void Tick(float Dt) override;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Power Shift",
              meta = (ClampMin = "150", ClampMax = "450"))
    float Reach = 280.f;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Power Shift")
    TSubclassOf<AActor> RulesClass;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Power Shift")
    TSubclassOf<AActor> GateClass;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Power Shift",
              meta = (ClampMin = "0.0", ClampMax = "3.0"))
    float LightScale = 1.f;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Power Shift")
    int32 Flags = 0;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Power Shift")
    TObjectPtr<AActor> Logic;
    UFUNCTION(BlueprintImplementableEvent, Category = "Power Shift")
    void OnCircuitChanged(int32 PreviousState, int32 CurrentState);
    UFUNCTION(BlueprintCallable, Category = "Power Shift")
    void RestartChamber() { bRequestReset = true; }

  private:
    bool bRequestReset = false, bReady = false, bConnected = true;
};
