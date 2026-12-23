#include "OrbitManagedActor.h"

#include "Components/SceneComponent.h"
#include "OrbitActors.h"
#include "OrbitScriptComponent.h"

AOrbitManagedActor::AOrbitManagedActor()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("OrbitRoot")));
    // A registered native component gets BeginPlay before the owning Blueprint's ReceiveBeginPlay.
    ScriptBridge = CreateDefaultSubobject<UOrbitScriptComponent>(TEXT("OrbitActorBridge"));
    ScriptBridge->bEditableWhenInherited = false;
}

void AOrbitManagedActor::SetScriptType(const TCHAR* ManagedType)
{
    ScriptBridge->ScriptType = ManagedType;
}

int32 AOrbitManagedActor::CallScriptFunction(int32 Index, int32 Value)
{
    return IsValid(ScriptBridge) ? ScriptBridge->CallScriptFunction(Index, Value) : -1;
}

int32 AOrbitManagedActor::CallScriptFrame(int32 Index, FOrbitCallFrame& Frame)
{
    return IsValid(ScriptBridge) ? ScriptBridge->CallScriptFrame(Index, Frame) : -1;
}

int32 AOrbitManagedActor::ReadReference(const FOrbitComponentReference& Reference, uint64& Out) const
{
    return IsValid(ScriptBridge) ? ScriptBridge->ReadReference(Reference, Out) : -1;
}

int32 AOrbitManagedActor::ReadScriptValue(int32 Slot, uint64& Out) const
{
    Out = 0;
    return -2;
}

int32 AOrbitManagedActor::WriteScriptValue(int32 Slot, uint32 Bits)
{
    return -2;
}

int32 AOrbitManagedActor::TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    return -2;
}

int32 AOrbitManagedActor::InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out)
{
    return -2;
}

int32 AOrbitManagedActor::InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame)
{
    return -2;
}

// FDamageEvent may be a derived point or radial event. Keep its actual reference on the synchronous UE stack.
struct AOrbitManagedActor::FDamageCall
{
    const FDamageEvent& Event;
    AController* Controller;
    AActor* Causer;
    bool bCalled = false;
};

float AOrbitManagedActor::DispatchManagedDamage(float Amount, const FDamageEvent& Event, AController* Controller,
                                                AActor* Causer)
{
    if (!IsInGameThread() || !IsValid(ScriptBridge) || !ScriptBridge->ActorKey)
        return Super::TakeDamage(Amount, Event, Controller, Causer);
    if (ActiveDamage || !FMath::IsFinite(Amount))
        return 0.f;
    FDamageCall Call{Event, Controller, Causer};
    TGuardValue<FDamageCall*> Guard(ActiveDamage, &Call);
    const int32 Bits = OrbitNative::DispatchScript(ScriptBridge->ActorKey, ScriptBridge->GetUniqueID(),
                                                   OrbitNative::EScriptOperation::TakeDamage, nullptr, Amount, 0);
    // The managed callback reserves negative NaN bit patterns for dispatch failures.
    float Result;
    FMemory::Memcpy(&Result, &Bits, sizeof(Result));
    return FMath::IsFinite(Result) ? Result : 0.f;
}

int32 AOrbitManagedActor::CallParentDamage(uint32 ScriptId, float Amount, float& Out)
{
    if (!ActiveDamage || ActiveDamage->bCalled || !FMath::IsFinite(Amount) || !IsValid(ScriptBridge) ||
        ScriptBridge->GetUniqueID() != ScriptId)
        return -1;
    ActiveDamage->bCalled = true;
    Out = Super::TakeDamage(Amount, ActiveDamage->Event, ActiveDamage->Controller, ActiveDamage->Causer);
    return 0;
}

int32 CDECL OrbitNative::CallParentDamage(uint64 ActorKey, uint32 ScriptId, float Amount, float* Out)
{
    auto* Actor = Cast<AOrbitManagedActor>(ResolveActor(ActorKey));
    return Actor && Out ? Actor->CallParentDamage(ScriptId, Amount, *Out) : -1;
}
