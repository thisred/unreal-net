#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "ShiftPlayer.generated.h"

class UCameraComponent;
class UInputMappingContext;
struct FInputActionValue;

UCLASS(Blueprintable)
class AShiftPlayer : public ACharacter
{
    GENERATED_BODY()

  public:
    AShiftPlayer();

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "View")
    TObjectPtr<UCameraComponent> Camera;

    bool ConsumeInteract();
    bool IsResetDown() const { return bResetDown; }
    void ResetView(const FVector &Feet);
    virtual void UnPossessed() override;

  protected:
    virtual void SetupPlayerInputComponent(UInputComponent *PlayerInputComponent) override;

  private:
    UPROPERTY(Transient)
    TObjectPtr<UInputMappingContext> Controls;

    bool bPendingInteract = false;
    bool bResetDown = false;

    void Move(const FInputActionValue &Value);
    void Look(const FInputActionValue &Value);
    void QuitPlay();
    void InteractPressed() { bPendingInteract = true; }
    void ResetPressed() { bResetDown = true; }
    void ResetReleased() { bResetDown = false; }
};
