#pragma once

#include "CoreMinimal.h"
#include "OrbitCallFrame.h"
#include "UObject/Interface.h"
#include "UObject/Object.h"
#include "OrbitManagedObject.generated.h"

UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UOrbitObjectBinding : public UInterface
{
    GENERATED_BODY()
};

/** Per-instance dispatch shared by managed objects with different native UE bases. */
class ORBITBRIDGE_API IOrbitObjectBinding
{
    GENERATED_BODY()

  public:
    virtual const TCHAR* OrbitManagedType() const { return nullptr; }
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const { return -2; }
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) { return -2; }
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) { return -2; }
    int32 DispatchBlueprint(int32 Slot, int32 Argument, int32& Out);
    int32 DispatchBlueprint(int32 Slot, FOrbitCallFrame& Frame);

  protected:
    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out) { return -2; }
    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame) { return -2; }
    int32 CallScriptFunction(int32 Index, int32 Value);
    // UObject bindings are materialized on the first call and do not need BeginPlay.
    void NotifyScriptReplication(int32 Index) { CallScriptFunction(Index, 0); }
    void NotifyScriptReplication(int32 Index, TFunction<void()> Callback)
    {
        if (IsInGameThread() && Index >= 0 && Callback)
            Callback();
    }
    int32 CallScriptFrame(int32 Index, FOrbitCallFrame& Frame);
    void PreserveScriptFailure(int32 Error)
    {
        if (ScriptDispatch.ActiveFrame)
            ScriptDispatch.ActiveFrame->PreserveFailure(Error);
    }

  private:
    FOrbitScriptDispatch ScriptDispatch;
};

/** Default native base for generated C# UObjects and the editor Blueprint host. */
UCLASS(Abstract, BlueprintType)
class ORBITBRIDGE_API UOrbitManagedObject : public UObject, public IOrbitObjectBinding
{
    GENERATED_BODY()
};
