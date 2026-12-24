#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "ShiftHUD.generated.h"

// A presentation-only snapshot. No room state is advanced while drawing.
UCLASS(Blueprintable)
class AShiftHUD : public AHUD
{
    GENERATED_BODY()

  public:
    int32 Room = 1;
    int32 Prompt = 0;
    float ResetProgress = 0.f;
    bool bShowMove = true;
    bool bComplete = false;
    bool bCharged = false;
    bool bBindingError = false;

    virtual void DrawHUD() override;
};
