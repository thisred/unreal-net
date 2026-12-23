#pragma once
#include "CoreMinimal.h"
#include "OrbitClick.generated.h"

UCLASS()
class UOrbitClick final : public UObject
{
    GENERATED_BODY()

  public:
    uint32 Id = 0;
    int32 Slot = -1;
    int32 Signal = -1;

    UFUNCTION()
    void Invoke();
};
