#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "OrbitManagedObject.generated.h"

/** Native storage for a generated C# UObject. Only the generated class knows its property slots. */
UCLASS(Abstract, BlueprintType)
class ORBITBRIDGE_API UOrbitManagedObject : public UObject
{
    GENERATED_BODY()

  public:
    virtual const TCHAR* OrbitManagedType() const { return nullptr; }
    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const { return -2; }
    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) { return -2; }
    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) { return -2; }
};
