#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "OrbitCallFrame.h"
#include "OrbitComponentReference.h"
#include "OrbitScriptComponent.generated.h"

class IOrbitManagedOwner;

// Both UE component roots dispatch through the same per-instance script slot.
// The owner bridge and legacy [OrbitScript] components keep their existing slots.
class ORBITBRIDGE_API FOrbitComponentBinding
{
  public:
    static FOrbitComponentBinding* From(UActorComponent* Component);
    virtual ~FOrbitComponentBinding() = default;
    virtual const TCHAR* OrbitComponentType() const { return nullptr; }
    virtual const UClass* OrbitRequiredOwner() const { return nullptr; }
    bool BindRegisteredActor(bool bBeforeOwner = false);
    bool IsScriptBound() const { return ActorKey != 0; }
    void DetachActor(uint64 Key);
    void ConfigureScriptTick(bool bEnabled);
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const { return -2; }
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) { return -2; }
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) { return -2; }
    int32 DispatchBlueprint(int32 Slot, int32 Argument, int32& Out);
    int32 DispatchBlueprint(int32 Slot, FOrbitCallFrame& Frame);

  protected:
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out) { return -2; }
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame) { return -2; }
    int32 CallScriptFunction(int32 Index, int32 Value);
    void NotifyScriptReplication(int32 Index);
    void NotifyScriptReplication(int32 Index, TFunction<void()> Callback);
    int32 CallScriptFrame(int32 Index, FOrbitCallFrame& Frame);
    void PreserveScriptFailure(int32 Error);
    int32 ReadReference(const FOrbitComponentReference& Reference, uint64& Out) const;
    void BeginScript();
    void TickScript(float DeltaTime);
    void EndScript(EEndPlayReason::Type EndPlayReason);
    int32 DispatchNamedEvent(const FString& Name, int32 Value);

  private:
    friend class IOrbitManagedOwner;
    virtual UActorComponent* OrbitComponent() = 0;
    virtual const FString& ScriptName() const = 0;
    virtual IOrbitManagedOwner* GetManagedOwner() const { return nullptr; }

    uint64 ActorKey = 0;
    uint32 AttemptedMount = 0;
    struct FPendingNotify
    {
        int32 Slot;
        TFunction<void()> Invoke;
    };
    TArray<FPendingNotify> PendingScriptRepNotifies;
    FOrbitScriptDispatch ScriptDispatch;
    bool bDispatchTick = true;
    bool bSuspendedBridgeTick = false;
    bool bOwnerRejected = false;
};

UCLASS(BlueprintType, ClassGroup = (Orbit), meta = (BlueprintSpawnableComponent))
class ORBITBRIDGE_API UOrbitScriptComponent : public UActorComponent, public FOrbitComponentBinding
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

    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const override;
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) override;
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) override;

  protected:
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out) override;
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame) override;
    virtual void BeginPlay() override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType,
                               FActorComponentTickFunction* ThisTickFunction) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

  private:
    friend class IOrbitManagedOwner;
    // The UE registered subobject list stores raw pointers.
    UPROPERTY(Transient, DuplicateTransient)
    TArray<TObjectPtr<UObject>> NetworkObjects;

    virtual UActorComponent* OrbitComponent() override { return this; }
    virtual const FString& ScriptName() const override { return ScriptType; }
    virtual IOrbitManagedOwner* GetManagedOwner() const override;
};

UCLASS(Abstract, BlueprintType)
class ORBITBRIDGE_API UOrbitScriptSceneComponent : public USceneComponent, public FOrbitComponentBinding
{
    GENERATED_BODY()

  public:
    UOrbitScriptSceneComponent();

    UFUNCTION(BlueprintCallable, Category = "Orbit")
    int32 SendScriptEvent(const FString& Name, int32 Value);

  protected:
    FString ScriptType;
    virtual void BeginPlay() override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType,
                               FActorComponentTickFunction* ThisTickFunction) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

  private:
    virtual UActorComponent* OrbitComponent() override { return this; }
    virtual const FString& ScriptName() const override { return ScriptType; }
};
