#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OrbitComponentReference.h"
#include "OrbitScriptComponent.generated.h"

class AOrbitManagedActor;
struct FOrbitCallFrame;

UCLASS(BlueprintType, ClassGroup = (Orbit), meta = (BlueprintSpawnableComponent))
class ORBITBRIDGE_API UOrbitScriptComponent : public UActorComponent
{
    GENERATED_BODY()

  public:
    UOrbitScriptComponent();
#if WITH_EDITOR
    virtual bool CanEditChange(const FProperty* InProperty) const override;
#endif

    /** Fully qualified script name in Orbit.Game. Leave empty to disable the binding. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orbit")
    FString ScriptType;

    /** Dispatch synchronously to the current script instance. Negative values indicate failure. */
    UFUNCTION(BlueprintCallable, Category = "Orbit")
    int32 SendScriptEvent(const FString& Name, int32 Value);

    bool BindRegisteredActor();
    void DetachActor(uint64 Key);
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits);
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite);
    int32 DispatchBlueprint(int32 Slot, int32 Argument, int32& Out);
    int32 DispatchBlueprint(int32 Slot, FOrbitCallFrame& Frame);

  protected:
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out);
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame);
    int32 CallScriptFunction(int32 Index, int32 Value);
    int32 CallScriptFrame(int32 Index, FOrbitCallFrame& Frame);
    int32 ReadReference(const FOrbitComponentReference& Reference, uint64& Out) const;
    virtual void BeginPlay() override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType,
                               FActorComponentTickFunction* ThisTickFunction) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

  private:
    friend class AOrbitManagedActor;

    AOrbitManagedActor* GetManagedOwner() const;

    uint64 ActorKey = 0;
    uint32 AttemptedMount = 0;
    bool bDispatching = false;
    int32 BlueprintDepth = 0;
    FOrbitCallFrame* ActiveFrame = nullptr;
    bool bTickFailed = false;
};
