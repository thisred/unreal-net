#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "NativeRules.generated.h"

UCLASS(Blueprintable)
class ANativeRules : public AActor
{
    GENERATED_BODY()
  public:
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Calibration")
    int32 StateFlags = 0;
    UPROPERTY(EditDefaultsOnly, Category = "Calibration", meta = (ClampMin = "0", ClampMax = "1200"))
    int32 ReleaseDelayMs = 120;
    UFUNCTION(BlueprintCallable, Category = "Calibration")
    int32 Advance(int32 Inputs);

  private:
    int32 DelayMs = 0;
    int32 StableMs = 0;
    int32 ReleaseMs = 0;
};
