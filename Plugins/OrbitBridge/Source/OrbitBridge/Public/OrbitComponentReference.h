#pragma once

#include "CoreMinimal.h"
#include "OrbitComponentReference.generated.h"

USTRUCT(BlueprintType)
struct ORBITBRIDGE_API FOrbitComponentReference
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orbit")
    FName ComponentName;
};
