#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "OrbitWorldSubsystem.generated.h"

class UPrimitiveComponent;
struct FHitResult;
using FOrbitOverlapSink = int32(CDECL*)(uint64 Source, uint64 Actor, uint64 Component, int32 BodyIndex, uint8 Flags);

UCLASS()
class ORBITBRIDGE_API UOrbitWorldSubsystem final : public UWorldSubsystem
{
    GENERATED_BODY()

  public:
    virtual void OnWorldBeginPlay(UWorld& InWorld) override;
    virtual void OnWorldEndPlay(UWorld& InWorld) override;
    virtual void Deinitialize() override;
    void Stop();
    void ObserveOverlaps(UPrimitiveComponent* Source, FOrbitOverlapSink Sink);

  private:
    UFUNCTION()
    void BeginComponentOverlap(UPrimitiveComponent* Source, AActor* OtherActor, UPrimitiveComponent* OtherComponent,
                               int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);
    UFUNCTION()
    void EndComponentOverlap(UPrimitiveComponent* Source, AActor* OtherActor, UPrimitiveComponent* OtherComponent,
                             int32 OtherBodyIndex);
    void QueueOverlap(UPrimitiveComponent* Source, AActor* OtherActor, UPrimitiveComponent* OtherComponent,
                      int32 BodyIndex, uint8 Flags);
    FOrbitOverlapSink OverlapSink = nullptr;
    uint32 Session = 0;
};
