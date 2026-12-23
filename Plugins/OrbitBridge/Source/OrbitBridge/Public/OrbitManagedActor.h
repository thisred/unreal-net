#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrbitComponentReference.h"
#include "OrbitManagedActor.generated.h"

class UOrbitScriptComponent;

UCLASS(Abstract, Blueprintable, BlueprintType)
class ORBITBRIDGE_API AOrbitManagedActor : public AActor
{
    GENERATED_BODY()

  public:
    AOrbitManagedActor();

  protected:
    void SetScriptType(const TCHAR* ManagedType);
    int32 CallScriptFunction(int32 Index, int32 Value);
    int32 ReadReference(const FOrbitComponentReference& Reference, uint64& Out) const;
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const;

  private:
    friend class UOrbitScriptComponent;

    UPROPERTY()
    TObjectPtr<UOrbitScriptComponent> ScriptBridge;
};
