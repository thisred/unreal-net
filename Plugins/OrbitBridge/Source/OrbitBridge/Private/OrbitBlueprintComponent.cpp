#include "OrbitBlueprintComponent.h"

#include "OrbitBlueprintBinding.h"

void UOrbitBlueprintComponent::ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                                               const TArray<FOrbitBlueprintFunction>& Functions,
                                               const TMap<FName, FOrbitBlueprintEnum>& Enums, UClass* DeclaringClass)
{
    ScriptType = FOrbitBlueprintBinding::Configure(this, Name, Schema, Slots, Functions, Enums, DeclaringClass);
}

const FString& UOrbitBlueprintComponent::GetManagedName() const
{
    return FOrbitBlueprintBinding::GetManagedName(this);
}

uint64 UOrbitBlueprintComponent::GetManagedSchema() const
{
    return FOrbitBlueprintBinding::GetManagedSchema(this);
}

int32 UOrbitBlueprintComponent::DispatchManagedFunction(FName Method, int32 Argument)
{
    return FOrbitBlueprintBinding::DispatchFunction(this, Method, Argument);
}

FOrbitBlueprintPacket UOrbitBlueprintComponent::DispatchManagedFrame(FName Method,
                                                                     const TArray<FOrbitBlueprintValue>& Inputs)
{
    return FOrbitBlueprintBinding::DispatchFrame(this, Method, Inputs);
}

int32 UOrbitBlueprintComponent::InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out)
{
    return FOrbitBlueprintBinding::InvokeEvent(this, Slot, Argument, Out);
}

int32 UOrbitBlueprintComponent::InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame)
{
    return FOrbitBlueprintBinding::InvokeFrame(this, Slot, Frame);
}

int32 UOrbitBlueprintComponent::ReadScriptValue(int32 Slot, uint64& Out) const
{
    return FOrbitBlueprintBinding::Read(this, Slot, Out);
}

int32 UOrbitBlueprintComponent::WriteScriptValue(int32 Slot, uint32 Bits)
{
    return FOrbitBlueprintBinding::Write(this, Slot, Bits);
}

int32 UOrbitBlueprintComponent::TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    return FOrbitBlueprintBinding::Transfer(this, Slot, Kind, Data, Count, bWrite);
}

void UOrbitBlueprintSceneComponent::ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                                                    const TArray<FOrbitBlueprintFunction>& Functions,
                                                    const TMap<FName, FOrbitBlueprintEnum>& Enums, UClass* DeclaringClass)
{
    ScriptType = FOrbitBlueprintBinding::Configure(this, Name, Schema, Slots, Functions, Enums, DeclaringClass);
}

const FString& UOrbitBlueprintSceneComponent::GetManagedName() const
{
    return FOrbitBlueprintBinding::GetManagedName(this);
}

uint64 UOrbitBlueprintSceneComponent::GetManagedSchema() const
{
    return FOrbitBlueprintBinding::GetManagedSchema(this);
}

int32 UOrbitBlueprintSceneComponent::DispatchManagedFunction(FName Method, int32 Argument)
{
    return FOrbitBlueprintBinding::DispatchFunction(this, Method, Argument);
}

FOrbitBlueprintPacket UOrbitBlueprintSceneComponent::DispatchManagedFrame(FName Method,
                                                                          const TArray<FOrbitBlueprintValue>& Inputs)
{
    return FOrbitBlueprintBinding::DispatchFrame(this, Method, Inputs);
}

int32 UOrbitBlueprintSceneComponent::InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out)
{
    return FOrbitBlueprintBinding::InvokeEvent(this, Slot, Argument, Out);
}

int32 UOrbitBlueprintSceneComponent::InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame)
{
    return FOrbitBlueprintBinding::InvokeFrame(this, Slot, Frame);
}

int32 UOrbitBlueprintSceneComponent::ReadScriptValue(int32 Slot, uint64& Out) const
{
    return FOrbitBlueprintBinding::Read(this, Slot, Out);
}

int32 UOrbitBlueprintSceneComponent::WriteScriptValue(int32 Slot, uint32 Bits)
{
    return FOrbitBlueprintBinding::Write(this, Slot, Bits);
}

int32 UOrbitBlueprintSceneComponent::TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    return FOrbitBlueprintBinding::Transfer(this, Slot, Kind, Data, Count, bWrite);
}
