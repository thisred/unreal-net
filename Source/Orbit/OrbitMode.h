#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "OrbitMode.generated.h"

class AMonster;
class UOrbitPanel;

UCLASS()
class AOrbitMode final : public AGameModeBase
{
    GENERATED_BODY()

  public:
    AOrbitMode();
    virtual void BeginPlay() override;

  private:
    UOrbitPanel* ShowPanel();
    void RunMonsterProbe();

    FString MonsterProbeDir;
    TArray<TWeakObjectPtr<AMonster>> Monsters;
    TWeakObjectPtr<UOrbitPanel> ProbePanel;
    int32 MonsterStep = -1;
};
