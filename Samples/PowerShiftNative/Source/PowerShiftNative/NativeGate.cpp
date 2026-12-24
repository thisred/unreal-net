#include "NativeGate.h"
#include "Components/SceneComponent.h"

ANativeGate::ANativeGate()
{
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Carriage"));
}

float ANativeGate::Drive(float DeltaSeconds, bool Requested, bool Occupied, bool Restart)
{
    const bool bRaise = Requested || (Occupied && Progress > 0);
    const float Time = FMath::Max(.1f, bRaise ? OpenSeconds : CloseSeconds);
    const float Next =
        Restart ? 0.f : FMath::FInterpConstantTo(Progress, bRaise ? 1.f : 0.f, DeltaSeconds, 1.f / Time);
    if (Next != Progress)
    {
        FVector Position = GetActorLocation();
        Position.Z = 268.f * Next * Next * (3.f - 2.f * Next);
        SetActorLocation(Position);
        Progress = Next;
    }
    return Progress;
}
