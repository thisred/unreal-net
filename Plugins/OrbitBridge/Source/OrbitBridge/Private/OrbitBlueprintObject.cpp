#include "OrbitBlueprintObject.h"

#include "OrbitBlueprintBinding.h"

void UOrbitBlueprintObject::ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                                            const TArray<FOrbitBlueprintFunction>& Functions,
                                            const TMap<FName, FOrbitBlueprintEnum>& Enums, UClass* DeclaringClass)
{
    FOrbitBlueprintBinding::Configure(this, Name, Schema, Slots, Functions, Enums, DeclaringClass);
}

const FString& UOrbitBlueprintObject::GetManagedName() const
{
    return FOrbitBlueprintBinding::GetManagedName(this);
}

uint64 UOrbitBlueprintObject::GetManagedSchema() const
{
    return FOrbitBlueprintBinding::GetManagedSchema(this);
}

int32 UOrbitBlueprintObject::DispatchManagedFunction(FName Method, int32 Argument)
{
    return FOrbitBlueprintBinding::DispatchFunction(this, Method, Argument);
}

FOrbitBlueprintPacket UOrbitBlueprintObject::DispatchManagedFrame(FName Method,
                                                                  const TArray<FOrbitBlueprintValue>& Inputs)
{
    return FOrbitBlueprintBinding::DispatchFrame(this, Method, Inputs);
}

int32 UOrbitBlueprintObject::InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out)
{
    return FOrbitBlueprintBinding::InvokeEvent(this, Slot, Argument, Out);
}

int32 UOrbitBlueprintObject::InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame)
{
    return FOrbitBlueprintBinding::InvokeFrame(this, Slot, Frame);
}

int32 UOrbitBlueprintObject::ReadScriptValue(int32 Slot, uint64& Out) const
{
    return FOrbitBlueprintBinding::Read(this, Slot, Out);
}

int32 UOrbitBlueprintObject::WriteScriptValue(int32 Slot, uint32 Bits)
{
    return FOrbitBlueprintBinding::Write(this, Slot, Bits);
}

int32 UOrbitBlueprintObject::TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    return FOrbitBlueprintBinding::Transfer(this, Slot, Kind, Data, Count, bWrite);
}
