#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OrbitScriptComponent.generated.h"

UCLASS(BlueprintType, ClassGroup = (Orbit), meta = (BlueprintSpawnableComponent))
class ORBITBRIDGE_API UOrbitScriptComponent final : public UActorComponent
{
    GENERATED_BODY()

  public:
    UOrbitScriptComponent();

    /** Fully qualified script name in Orbit.Game. Leave empty to disable the binding. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orbit")
    FString ScriptType;

    /** Dispatch synchronously to the current script instance. Negative values indicate failure. */
    UFUNCTION(BlueprintCallable, Category = "Orbit")
    int32 SendScriptEvent(const FString& Name, int32 Value);

    bool BindRegisteredActor();
    void DetachActor(uint64 Key);

  protected:
    virtual void BeginPlay() override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType,
                               FActorComponentTickFunction* ThisTickFunction) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

  private:
    uint64 ActorKey = 0;
    uint32 AttemptedMount = 0;
    bool bDispatching = false;
    bool bTickFailed = false;
};
