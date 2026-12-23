#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "OrbitMode.generated.h"

UCLASS()
class AOrbitMode final : public AGameModeBase
{
    GENERATED_BODY()

  public:
    AOrbitMode();
    virtual void BeginPlay() override;
};
