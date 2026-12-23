#include "OrbitScriptComponent.h"

#include "GameFramework/Actor.h"
#include "OrbitActors.h"

UOrbitScriptComponent::UOrbitScriptComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = true;
    PrimaryComponentTick.bRunOnAnyThread = false;
}

void UOrbitScriptComponent::BeginPlay()
{
    Super::BeginPlay();
    if (!IsInGameThread())
        return;
    const uint64 RegisteredKey = OrbitNative::FindActorKey(GetOwner());
    if (!BindRegisteredActor() && RegisteredKey)
        OrbitNative::DestroyActor(RegisteredKey);
}

bool UOrbitScriptComponent::BindRegisteredActor()
{
    if (!IsInGameThread() || IsBeingDestroyed())
        return false;
    if (ActorKey || !HasBegunPlay() || ScriptType.IsEmpty())
        return true;
    ActorKey = OrbitNative::RegisterScriptActor(GetOwner(), AttemptedMount);
    if (!ActorKey)
        return false;
    AttemptedMount = static_cast<uint32>(ActorKey >> 32);
    bTickFailed = false;

    TGuardValue<bool> Guard(bDispatching, true);
    const int32 Result =
        OrbitNative::DispatchScript(ActorKey, GetUniqueID(), OrbitNative::EScriptOperation::Begin, &ScriptType, 0.f, 0);
    if (Result < 0)
    {
        ActorKey = 0;
        UE_LOG(LogTemp, Error, TEXT("Orbit script %s failed to start (%d)."), *ScriptType, Result);
        return false;
    }
    return ActorKey != 0;
}

void UOrbitScriptComponent::DetachActor(uint64 Key)
{
    if (ActorKey == Key)
        ActorKey = 0;
}

void UOrbitScriptComponent::TickComponent(float DeltaTime, ELevelTick TickType,
                                          FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    if (!IsInGameThread() || bDispatching || IsBeingDestroyed())
        return;
    // A level actor can begin play before the host mounts, and can outlive a session.
    if (!ActorKey)
        BindRegisteredActor();
    if (!ActorKey || bTickFailed)
        return;
    TGuardValue<bool> Guard(bDispatching, true);
    const int32 Result = OrbitNative::DispatchScript(ActorKey, GetUniqueID(), OrbitNative::EScriptOperation::Tick,
                                                     nullptr, DeltaTime, 0);
    if (Result < 0 && ActorKey)
    {
        bTickFailed = true;
        UE_LOG(LogTemp, Error, TEXT("Orbit script %s stopped ticking (%d)."), *ScriptType, Result);
    }
}

int32 UOrbitScriptComponent::SendScriptEvent(const FString& Name, int32 Value)
{
    if (!IsInGameThread() || !ActorKey || bDispatching || IsBeingDestroyed() || Name.IsEmpty())
        return -1;
    TGuardValue<bool> Guard(bDispatching, true);
    return OrbitNative::DispatchScript(ActorKey, GetUniqueID(), OrbitNative::EScriptOperation::Event, &Name, 0.f,
                                       Value);
}

void UOrbitScriptComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    // Destroy can be called from inside a script callback, including BeginPlay.
    const uint64 RetiredKey = ActorKey;
    ActorKey = 0;
    AttemptedMount = 0;
    if (IsInGameThread() && RetiredKey)
    {
        const int32 Result = OrbitNative::DispatchScript(RetiredKey, GetUniqueID(), OrbitNative::EScriptOperation::End,
                                                         nullptr, 0.f, static_cast<int32>(EndPlayReason));
        if (Result < 0)
            UE_LOG(LogTemp, Error, TEXT("Orbit script %s failed to end (%d)."), *ScriptType, Result);
    }
    Super::EndPlay(EndPlayReason);
}
