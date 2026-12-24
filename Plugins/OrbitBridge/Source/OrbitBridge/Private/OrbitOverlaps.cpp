#include "OrbitWorldSubsystem.h"

#include "Components/PrimitiveComponent.h"
#include "OrbitActors.h"

void UOrbitWorldSubsystem::ObserveOverlaps(UPrimitiveComponent* Source, FOrbitOverlapSink Sink)
{
    if (Sink)
    {
        // One stable Orbit.Bindings entry point for all watched components, never a game DLL delegate.
        OverlapSink = Sink;
        Source->OnComponentBeginOverlap.AddUniqueDynamic(this, &UOrbitWorldSubsystem::BeginComponentOverlap);
        Source->OnComponentEndOverlap.AddUniqueDynamic(this, &UOrbitWorldSubsystem::EndComponentOverlap);
    }
    else
    {
        Source->OnComponentBeginOverlap.RemoveDynamic(this, &UOrbitWorldSubsystem::BeginComponentOverlap);
        Source->OnComponentEndOverlap.RemoveDynamic(this, &UOrbitWorldSubsystem::EndComponentOverlap);
    }
}

void UOrbitWorldSubsystem::BeginComponentOverlap(UPrimitiveComponent* Source, AActor* OtherActor,
    UPrimitiveComponent* OtherComponent, int32 OtherBodyIndex, bool bFromSweep, const FHitResult&)
{
    QueueOverlap(Source, OtherActor, OtherComponent, OtherBodyIndex, bFromSweep ? 3 : 1);
}

void UOrbitWorldSubsystem::EndComponentOverlap(UPrimitiveComponent* Source, AActor* OtherActor,
    UPrimitiveComponent* OtherComponent, int32 OtherBodyIndex)
{
    QueueOverlap(Source, OtherActor, OtherComponent, OtherBodyIndex, 0);
}

void UOrbitWorldSubsystem::QueueOverlap(UPrimitiveComponent* Source, AActor* OtherActor,
    UPrimitiveComponent* OtherComponent, int32 BodyIndex, uint8 Flags)
{
    using namespace OrbitNative;
    if (!IsInGameThread() || !Session || !OverlapSink)
        return;
    FOrbitMountScope Scope(Session);
    uint64 Key = 0;
    if (TrackActorComponent(Source, &Key) != 0 || Key >> 32 != Session)
        return;
    // UE can broadcast EndOverlap while tearing down the other body.
    const uint64 Actor = BorrowActor(OtherActor);
    uint64 Component = 0;
    if (Actor && IsValid(OtherComponent) && OtherComponent->GetOwner() == OtherActor)
        TrackActorComponent(OtherComponent, &Component);
    if (OverlapSink(Key, Actor, Component, BodyIndex, Flags) != 0)
        UE_LOG(LogTemp, Error, TEXT("Orbit could not enqueue a component overlap."));
}
