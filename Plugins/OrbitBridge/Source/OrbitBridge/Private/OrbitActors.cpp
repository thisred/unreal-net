#include "OrbitActors.h"

#include "Components/SceneComponent.h"
#include "Engine/TargetPoint.h"
#include "Engine/World.h"
#include "UObject/ObjectKey.h"

namespace OrbitNative
{
static_assert(sizeof(FOrbitVector) == 24);

namespace
{
// The lower half of the slot range belongs to widgets. An issued actor slot is never recycled within a mount.
constexpr uint32 ActorBit = 0x80000000u;
uint32 ActorMount = 0;
uint32 LastActorSlot = ActorBit;
TWeakObjectPtr<UWorld> ActorWorld;
TMap<uint64, TWeakObjectPtr<AActor>> Actors;
TMap<FObjectKey, uint64> ActorKeys;
FDelegateHandle DestroyedHandler;

void ForgetActor(AActor* Actor)
{
    uint64 Key;
    if (!ActorKeys.IsEmpty() && ActorKeys.RemoveAndCopyValue(FObjectKey(Actor), Key))
    {
        Actors.Remove(Key);
    }
}

bool InCurrentWorld(UWorld* World, AActor* Actor)
{
    return World && !World->bIsTearingDown && IsValid(Actor) && !Actor->IsActorBeingDestroyed() &&
           Actor->GetWorld() == World;
}
} // namespace

bool MountActors(UWorld* World, uint32 Mount)
{
    if (!IsInGameThread() || ActorMount || !Mount || !IsValid(World) || World->bIsTearingDown || !World->IsGameWorld())
        return false;

    ActorWorld = World;
    ActorMount = Mount;
    LastActorSlot = ActorBit;
    DestroyedHandler = World->AddOnActorDestroyedHandler(FOnActorDestroyed::FDelegate::CreateStatic(&ForgetActor));
    return true;
}

void UnmountActors()
{
    if (!IsInGameThread() || !ActorMount)
        return;
    UWorld* World = ActorWorld.Get();
    if (World)
        World->RemoveOnActorDestroyedHandler(DestroyedHandler);

    // Destroy can re-enter game code. Invalidate every handle before the first callback.
    auto Retired = MoveTemp(Actors);
    ActorKeys.Reset();
    ActorMount = 0;
    ActorWorld.Reset();
    DestroyedHandler.Reset();
    for (const auto& Pair : Retired)
    {
        AActor* Actor = Pair.Value.Get();
        if (InCurrentWorld(World, Actor))
            Actor->Destroy();
    }
}

FVector ToVector(const FOrbitVector& Value)
{
    return FVector(Value.X, Value.Y, Value.Z);
}

FOrbitVector FromVector(const FVector& Value)
{
    return {Value.X, Value.Y, Value.Z};
}

AActor* ResolveActor(uint64 Key)
{
    if (!IsInGameThread() || !ActorMount || (Key >> 32) != ActorMount || !(Key & ActorBit))
        return nullptr;
    const TWeakObjectPtr<AActor>* Ref = Actors.Find(Key);
    AActor* Actor = Ref ? Ref->Get() : nullptr;
    return InCurrentWorld(ActorWorld.Get(), Actor) ? Actor : nullptr;
}

uint64 FindActorKey(AActor* Actor)
{
    if (!IsInGameThread() || !InCurrentWorld(ActorWorld.Get(), Actor))
        return 0;
    return ActorKeys.FindRef(FObjectKey(Actor));
}

int32 CDECL SpawnTargetPoint(uint32 Mount, const FOrbitVector* Position, uint64* Out)
{
    if (!IsInGameThread() || !Position || !Out)
        return -2;
    *Out = 0;
    UWorld* World = ActorWorld.Get();
    if (Mount != ActorMount || !World || World->bIsTearingDown)
        return -1;
    if (LastActorSlot == MAX_uint32 || !FMath::IsFinite(Position->X) || !FMath::IsFinite(Position->Y) ||
        !FMath::IsFinite(Position->Z))
        return -2;

    const uint64 Key = (static_cast<uint64>(Mount) << 32) | ++LastActorSlot;
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    ATargetPoint* Actor = World->SpawnActor<ATargetPoint>(ToVector(*Position), FRotator::ZeroRotator, Params);
    if (!InCurrentWorld(World, Actor))
        return -2;
    if (Mount != ActorMount || !Actor->GetRootComponent())
    {
        Actor->Destroy();
        return -2;
    }
    Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
    Actor->Tags.AddUnique(TEXT("Orbit.Managed"));
    Actors.Add(Key, Actor);
    ActorKeys.Add(FObjectKey(Actor), Key);
    *Out = Key;
    return 0;
}

int32 CDECL ActorIsValid(uint64 Key, uint8* Out)
{
    if (!IsInGameThread() || !Out)
        return -2;
    *Out = ResolveActor(Key) ? 1 : 0;
    return 0;
}

int32 CDECL DestroyActor(uint64 Key)
{
    AActor* Actor = ResolveActor(Key);
    if (!Actor)
        return -1;
    return Actor->Destroy() ? 0 : -2;
}
} // namespace OrbitNative
