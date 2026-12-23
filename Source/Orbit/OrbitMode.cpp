#include "OrbitMode.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "OrbitPanel.h"
#include "TimerManager.h"

AOrbitMode::AOrbitMode()
{
    DefaultPawnClass = nullptr;
    HUDClass = nullptr;
}

void AOrbitMode::BeginPlay()
{
    Super::BeginPlay();
    UOrbitPanel* Panel = ShowPanel();
    MonsterProbeDir = FPlatformMisc::GetEnvironmentVariable(TEXT("ORBIT_MONSTER_PROBE"));
    if (!MonsterProbeDir.IsEmpty())
    {
        ProbePanel = Panel;
        GetWorldTimerManager().SetTimerForNextTick(this, &AOrbitMode::RunMonsterProbe);
    }
}

UOrbitPanel* AOrbitMode::ShowPanel()
{
    if (APlayerController* Player = GetWorld()->GetFirstPlayerController())
    {
        UOrbitPanel* Panel = CreateWidget<UOrbitPanel>(Player);
        Panel->AddToViewport();
        Player->bShowMouseCursor = true;
        Player->SetInputMode(FInputModeUIOnly().SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock));
        return Panel;
    }
    return nullptr;
}
