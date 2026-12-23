#include "OrbitPanel.h"

#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/TextureRenderTarget2D.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
UStaticMeshComponent *FindPreviewMesh(UWorld *World)
{
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (!It->ActorHasTag(TEXT("Orbit.Managed")))
            continue;
        for (UStaticMeshComponent *Mesh : TInlineComponentArray<UStaticMeshComponent *>(*It))
        {
            if (IsValid(Mesh) && Mesh->GetFName() == TEXT("SignalMesh"))
                return Mesh;
        }
    }
    return nullptr;
}
} // namespace

void UOrbitPanel::RefreshPreview()
{
    if (!FApp::CanEverRender() || !GetOwningPlayer())
        return;
    UStaticMeshComponent *Mesh = PreviewMesh.Get();
    if (!Mesh)
    {
        Mesh = FindPreviewMesh(GetWorld());
        PreviewMesh = Mesh;
        bShowPreview = false;
    }
    if (!Mesh || !Mesh->IsVisible() || !Mesh->GetStaticMesh())
    {
        bShowPreview = false;
        return;
    }
    const FTransform Transform = Mesh->GetComponentTransform();
    UMaterialInterface *Material = Mesh->GetMaterial(0);
    auto *Dynamic = Cast<UMaterialInstanceDynamic>(Material);
    static const FName PatternName(TEXT("Pattern"));
    static const FName TintName(TEXT("Color"));
    UTexture *Pattern = Dynamic ? Dynamic->K2_GetTextureParameterValue(PatternName) : nullptr;
    const FLinearColor Tint = Dynamic ? Dynamic->K2_GetVectorParameterValue(TintName) : FLinearColor::White;
    if (bShowPreview && PreviewAsset.Get() == Mesh->GetStaticMesh() && PreviewMaterial.Get() == Material &&
        PreviewPattern.Get() == Pattern && PreviewTint == Tint && PreviewTransform.Equals(Transform))
        return;

    if (!PreviewCapture)
    {
        auto *Surface =
            LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Orbit/Signals/M_SignalPreview.M_SignalPreview"));
        if (!Surface)
            return;
        auto *Target = NewObject<UTextureRenderTarget2D>(this);
        Target->RenderTargetFormat = RTF_RGBA16f;
        Target->ClearColor = FLinearColor(0.f, 0.f, 0.f, 1.f);
        Target->InitAutoFormat(448, 448);
        auto *Display = UMaterialInstanceDynamic::Create(Surface, this);
        Display->SetTextureParameterValue(TEXT("Capture"), Target);
        PreviewBrush.SetResourceObject(Display);
        PreviewBrush.DrawAs = ESlateBrushDrawType::Image;

        PreviewCapture = NewObject<USceneCaptureComponent2D>(GetOwningPlayer());
        PreviewCapture->TextureTarget = Target;
        PreviewCapture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
        PreviewCapture->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
        PreviewCapture->bCaptureEveryFrame = false;
        PreviewCapture->bCaptureOnMovement = false;
        PreviewCapture->FOVAngle = 36.f;
        PreviewCapture->RegisterComponent();
    }

    PreviewCapture->ClearShowOnlyComponents();
    PreviewCapture->ShowOnlyComponent(Mesh);
    const FRotator View(-22., 33., 0.);
    PreviewCapture->SetWorldLocationAndRotation(Transform.GetLocation() - View.Vector() * 430., View);
    PreviewCapture->CaptureSceneDeferred();
    PreviewTransform = Transform;
    PreviewAsset = Mesh->GetStaticMesh();
    PreviewMaterial = Material;
    PreviewPattern = Pattern;
    PreviewTint = Tint;
    bShowPreview = true;
}

void UOrbitPanel::ReleasePreview()
{
    bShowPreview = false;
    PreviewMesh.Reset();
    PreviewBrush.SetResourceObject(nullptr);
    if (IsValid(PreviewCapture))
        PreviewCapture->DestroyComponent();
    PreviewCapture = nullptr;
}
