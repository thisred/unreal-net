#pragma once
#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "OrbitPanel.generated.h"

class UButton;
class UTextBlock;
class UProgressBar;
class USceneCaptureComponent2D;
class UStaticMeshComponent;

UCLASS()
class UOrbitPanel final : public UUserWidget
{
    GENERATED_BODY()

  protected:
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    virtual void NativeTick(const FGeometry& Geometry, float DeltaSeconds) override;
    virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
                              FSlateWindowElementList& Elements, int32 LayerId, const FWidgetStyle& Style,
                              bool bParentEnabled) const override;

  private:
    void BuildView();
    void RunProbe();
    void RunPreviewProbe();
    void RefreshPreview();
    void ReleasePreview();

    UPROPERTY(Transient)
    TObjectPtr<USceneCaptureComponent2D> PreviewCapture;

    UPROPERTY(Transient)
    FSlateBrush PreviewBrush;

    TWeakObjectPtr<UStaticMeshComponent> PreviewMesh;
    TWeakObjectPtr<UObject> PreviewAsset;
    TWeakObjectPtr<UObject> PreviewMaterial;
    TWeakObjectPtr<UObject> PreviewPattern;
    FLinearColor PreviewTint = FLinearColor::White;
    FTransform PreviewTransform;
    bool bShowPreview = false;

    UPROPERTY(meta = (OrbitBind))
    TObjectPtr<UButton> Scan;

    UPROPERTY(meta = (OrbitBind))
    TObjectPtr<UButton> Reset;

    UPROPERTY(meta = (OrbitBind))
    TObjectPtr<UTextBlock> ScanLabel;

    UPROPERTY(meta = (OrbitBind))
    TObjectPtr<UTextBlock> ResetLabel;

    UPROPERTY(meta = (OrbitBind))
    TObjectPtr<UTextBlock> Headline;

    UPROPERTY(meta = (OrbitBind))
    TObjectPtr<UTextBlock> PercentLabel;

    UPROPERTY(meta = (OrbitBind))
    TObjectPtr<UTextBlock> CountLabel;

    UPROPERTY(meta = (OrbitBind))
    TObjectPtr<UTextBlock> Status;

    UPROPERTY(meta = (OrbitBind))
    TObjectPtr<UTextBlock> Sector;

    UPROPERTY(meta = (OrbitBind))
    TObjectPtr<UProgressBar> Signal;

    UPROPERTY(meta = (OrbitBind))
    TObjectPtr<UButton> Swap;

    UPROPERTY(meta = (OrbitBind))
    TObjectPtr<UTextBlock> SwapLabel;

    UPROPERTY(meta = (OrbitBind))
    TObjectPtr<UTextBlock> ModuleLabel;

    uint32 MountId = 0;
    float Elapsed = 0.f;
    FString ProbeDir;
    TWeakObjectPtr<AActor> ExternalProbe;
    int32 ProbeStep = 0;
    int32 PreviewStep = 0;
    int32 WaitFrames = 12;
    int32 LastResult = 0;
};
