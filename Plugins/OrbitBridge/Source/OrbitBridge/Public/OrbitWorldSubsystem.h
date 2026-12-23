#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "OrbitWorldSubsystem.generated.h"

UCLASS()
class ORBITBRIDGE_API UOrbitWorldSubsystem final : public UWorldSubsystem
{
    GENERATED_BODY()

  public:
    virtual void OnWorldBeginPlay(UWorld& InWorld) override;
    virtual void OnWorldEndPlay(UWorld& InWorld) override;
    virtual void Deinitialize() override;
    void Stop();

  private:
    uint32 Session = 0;
};
