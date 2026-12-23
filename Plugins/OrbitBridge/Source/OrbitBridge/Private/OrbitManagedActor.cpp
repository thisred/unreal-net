#include "OrbitManagedActor.h"

#include "Components/SceneComponent.h"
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

int32 AOrbitManagedActor::ReadReference(const FOrbitComponentReference& Reference, uint64& Out) const
{
    return IsValid(ScriptBridge) ? ScriptBridge->ReadReference(Reference, Out) : -1;
}

int32 AOrbitManagedActor::ReadScriptValue(int32 Slot, uint64& Out) const
{
    Out = 0;
    return -2;
}
