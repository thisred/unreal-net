#pragma once

#include "CoreMinimal.h"
#include "OrbitCallFrame.h"
#include "UObject/Object.h"
#include "OrbitManagedObject.generated.h"

/** Native storage and synchronous Blueprint callbacks for a generated C# UObject. */
UCLASS(Abstract, BlueprintType)
class ORBITBRIDGE_API UOrbitManagedObject : public UObject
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
    int32 CallScriptFrame(int32 Index, FOrbitCallFrame& Frame);
    void PreserveScriptFailure(int32 Error)
    {
        if (ScriptDispatch.ActiveFrame)
            ScriptDispatch.ActiveFrame->PreserveFailure(Error);
    }

  private:
    FOrbitScriptDispatch ScriptDispatch;
};
