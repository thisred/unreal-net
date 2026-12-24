#include "PowerLab.h"
#include "OrbitHUD.h"
#include "OrbitScenePreview.h"
#include "OrbitScriptTypes.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"

APowerLab::APowerLab()
{
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Facility"));
    Tags.AddUnique(TEXT("PowerShift.Lab"));
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
}

void APowerLab::OnConstruction(const FTransform &Transform)
{
    Super::OnConstruction(Transform);
#if WITH_EDITOR
    if (GetWorld() && !GetWorld()->IsGameWorld() && !IsRunningCommandlet() &&
        !UOrbitScenePreview::BuildScenePreview(this, TEXT("Facility"), LightScale))
        UE_LOG(LogTemp, Warning, TEXT("Run prepare to refresh the Power Shift preview."));
#endif
}

void APowerLab::BeginPlay()
{
    Super::BeginPlay();
    UOrbitScenePreview::ClearScenePreview(this);
    Logic = GetWorld()->SpawnActor<APowerRules>(
        RulesClass && RulesClass->IsChildOf(APowerRules::StaticClass()) ? RulesClass.Get() : APowerRules::StaticClass());
}

void APowerLab::Tick(float Dt)
{
    Super::Tick(Dt);
    if (!IsValid(Logic) || !Logic->HasActorBegunPlay()) return;
    auto *Rules = CastChecked<APowerRules>(Logic);
    if (!bReady)
    {
        const bool bUseGateBP = GateClass && GateClass->IsChildOf(APowerGate::StaticClass()) &&
                                !GateClass->HasAnyClassFlags(CLASS_Native);
        bReady = Rules->BuildLab(LightScale, bUseGateBP ? GateClass->GetPathName() : FString()) > 0;
    }
    auto *PC = UGameplayStatics::GetPlayerController(this, 0);
    if (!PC || !PC->GetPawn()) return;
    const bool Ok = bReady && Rules->TickLab(Dt, Reach, bRequestReset);
    if (Ok)
    {
        bRequestReset = false;
        const int32 Old = Flags;
        Flags = Rules->StateFlags;
        if (Old != Flags) OnCircuitChanged(Old, Flags);
    }
    if (bConnected == Ok) return;
    bConnected = Ok;
    if (auto *HUD = Cast<AOrbitHUD>(PC->GetHUD()))
        HUD->SetFallbackMessage(Ok ? TEXT("") : TEXT("Gameplay connection unavailable"),
                                Ok ? TEXT("") : TEXT("Check the UnrealBindings log."));
}
