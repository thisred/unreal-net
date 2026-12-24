#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "OrbitHUD.generated.h"

// Blittable command. A positive text length selects a UTF-16 slice and uses Width as the font size.
struct FOrbitHudCommand
{
    float X, Y, Width, Height;
    float R, G, B, A;
    int32 Offset, Length, Flags;
};

UCLASS(Blueprintable)
class ORBITBRIDGE_API AOrbitHUD : public AHUD
{
    GENERATED_BODY()

  public:
    virtual void DrawHUD() override;
    void SetFallbackMessage(const FString& Title = FString(), const FString& Detail = FString());
    FIntPoint GetHudSize() const;
    bool SetFrame(const FOrbitHudCommand* Data, int32 Count, const TCHAR* Text, int32 Length);

  private:
    FIntPoint LastSize = FIntPoint::ZeroValue;
    TArray<FOrbitHudCommand> Commands;
    TArray<TCHAR> Characters;
    FString FallbackTitle;
    FString FallbackDetail;
};

namespace OrbitNative
{
int32 CDECL ReadHudSize(uint64 Key, int32* Width, int32* Height);
int32 CDECL SubmitHud(uint64 Key, const FOrbitHudCommand* Data, int32 Count, const TCHAR* Text, int32 Length);
}
