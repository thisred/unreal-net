#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "NativeGate.generated.h"

UCLASS(Blueprintable)
class ANativeGate : public AActor
{
    GENERATED_BODY()
  public:
    ANativeGate();
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lift")
    float OpenSeconds = .55f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lift")
    float CloseSeconds = .55f;
    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Lift")
    float Progress = 0.f;
    UFUNCTION(BlueprintCallable, Category = "Lift")
    float Drive(float DeltaSeconds, bool Requested, bool Occupied, bool Restart);
};
