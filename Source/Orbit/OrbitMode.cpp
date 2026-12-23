#include "OrbitMode.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "OrbitPanel.h"

AOrbitMode::AOrbitMode()
{
    DefaultPawnClass = nullptr;
    HUDClass = nullptr;
}

void AOrbitMode::BeginPlay()
{
    Super::BeginPlay();
    if (APlayerController* Player = GetWorld()->GetFirstPlayerController())
    {
        UOrbitPanel* Panel = CreateWidget<UOrbitPanel>(Player);
        Panel->AddToViewport();
        Player->bShowMouseCursor = true;
        Player->SetInputMode(FInputModeUIOnly().SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock));
    }
}
