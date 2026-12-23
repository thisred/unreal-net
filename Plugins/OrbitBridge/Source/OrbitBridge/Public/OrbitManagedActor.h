#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrbitComponentReference.h"
#include "OrbitManagedActor.generated.h"

class UOrbitScriptComponent;
struct FOrbitCallFrame;

UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitManagedActor : public AActor
{
    GENERATED_BODY()

  public:
    AOrbitManagedActor();
    int32 CallParentDamage(uint32 ScriptId, float Amount, float& Out);

  protected:
    void SetScriptType(const TCHAR* ManagedType);
    int32 CallScriptFunction(int32 Index, int32 Value);
    int32 CallScriptFrame(int32 Index, FOrbitCallFrame& Frame);
    int32 ReadReference(const FOrbitComponentReference& Reference, uint64& Out) const;
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits);
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite);
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out);
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame);
    float DispatchManagedDamage(float Amount, const FDamageEvent& Event, AController* Controller, AActor* Causer);

  private:
    friend class UOrbitScriptComponent;
    struct FDamageCall;
    FDamageCall* ActiveDamage = nullptr;

    UPROPERTY()
    TObjectPtr<UOrbitScriptComponent> ScriptBridge;
};
