#include "OrbitScriptComponent.h"

#include "GameFramework/Actor.h"
#include "OrbitActors.h"
#include "OrbitManagedActor.h"

UOrbitScriptComponent::UOrbitScriptComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = true;
    PrimaryComponentTick.bRunOnAnyThread = false;
}

AOrbitManagedActor* UOrbitScriptComponent::GetManagedOwner() const
{
    auto* Actor = Cast<AOrbitManagedActor>(GetOwner());
    return Actor && Actor->ScriptBridge.Get() == this ? Actor : nullptr;
}

#if WITH_EDITOR
bool UOrbitScriptComponent::CanEditChange(const FProperty* InProperty) const
{
    if (InProperty && InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UOrbitScriptComponent, ScriptType) &&
        (GetClass() != StaticClass() || GetManagedOwner()))
        return false;
    return Super::CanEditChange(InProperty);
}
#endif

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

int32 UOrbitScriptComponent::CallScriptFunction(int32 Index, int32 Value)
{
    if (!IsInGameThread() || !ActorKey || bDispatching || IsBeingDestroyed())
        return -1;
    TGuardValue<bool> Guard(bDispatching, true);
    const int32 First = static_cast<int32>(OrbitNative::EScriptOperation::FirstFunction);
    return OrbitNative::DispatchScript(ActorKey, GetUniqueID(),
                                       static_cast<OrbitNative::EScriptOperation>(First + Index), nullptr, 0.f, Value);
}

int32 UOrbitScriptComponent::ReadReference(const FOrbitComponentReference& Reference, uint64& Out) const
{
    if (Reference.ComponentName.IsNone())
        return -2;
    const FString Name = Reference.ComponentName.ToString();
    return OrbitNative::FindSceneComponent(ActorKey, *Name, Name.Len(), &Out);
}

int32 UOrbitScriptComponent::ReadScriptValue(int32 Slot, uint64& Out) const
{
    if (const AOrbitManagedActor* Actor = GetManagedOwner())
        return Actor->ReadScriptValue(Slot, Out);
    Out = 0;
    return Slot == -1 ? 0 : -2;
}

int32 UOrbitScriptComponent::WriteScriptValue(int32 Slot, uint32 Bits)
{
    AOrbitManagedActor* Actor = GetManagedOwner();
    return Actor ? Actor->WriteScriptValue(Slot, Bits) : -2;
}

int32 UOrbitScriptComponent::InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out)
{
    AOrbitManagedActor* Actor = GetManagedOwner();
    return Actor ? Actor->InvokeScriptEvent(Slot, Argument, Out) : -2;
}

int32 UOrbitScriptComponent::DispatchBlueprint(int32 Slot, int32 Argument, int32& Out)
{
    if (!ActorKey || BlueprintDepth >= 16)
        return -1;
    // A Blueprint override can synchronously call its C# parent through the UE event thunk.
    TGuardValue<int32> Depth(BlueprintDepth, BlueprintDepth + 1);
    TGuardValue<bool> AllowParent(bDispatching, false);
    return InvokeScriptEvent(Slot, Argument, Out);
}

static UOrbitScriptComponent* ResolveScript(uint64 ActorKey, uint32 ScriptId)
{
    AActor* Actor = OrbitNative::ResolveActor(ActorKey);
    if (!Actor)
        return nullptr;
    for (auto* Script : TInlineComponentArray<UOrbitScriptComponent*>(Actor))
    {
        if (IsValid(Script) && Script->GetUniqueID() == ScriptId && !Script->IsBeingDestroyed())
            return Script;
    }
    return nullptr;
}

int32 CDECL OrbitNative::ReadScriptValue(uint64 ActorKey, uint32 ScriptId, int32 Slot, uint64* Out)
{
    auto* Script = ResolveScript(ActorKey, ScriptId);
    return Script && Out ? Script->ReadScriptValue(Slot, *Out) : -1;
}

int32 CDECL OrbitNative::WriteScriptValue(uint64 ActorKey, uint32 ScriptId, int32 Slot, uint32 Bits)
{
    auto* Script = ResolveScript(ActorKey, ScriptId);
    return Script ? Script->WriteScriptValue(Slot, Bits) : -1;
}

int32 CDECL OrbitNative::InvokeScriptEvent(uint64 ActorKey, uint32 ScriptId, int32 Slot, int32 Argument, int32* Out)
{
    auto* Script = ResolveScript(ActorKey, ScriptId);
    return Script && Out ? Script->DispatchBlueprint(Slot, Argument, *Out) : -1;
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
