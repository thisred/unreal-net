#pragma once

#include "CoreMinimal.h"
#include "UObject/UnrealType.h"

struct FOrbitPendingValue
{
    const FProperty* Field;
    void* Address;

    explicit FOrbitPendingValue(const FProperty* InField) : Field(InField), Address(Field->AllocateAndInitializeValue())
    {
    }
    ~FOrbitPendingValue()
    {
        Field->DestroyAndFreeValue(Address);
    }
    FOrbitPendingValue(const FOrbitPendingValue&) = delete;
    FOrbitPendingValue& operator=(const FOrbitPendingValue&) = delete;
};

namespace OrbitElements
{
constexpr int32 MaxBytes = 65536;
const FProperty* MemberAt(UScriptStruct* Type, int32 Ordinal);
bool Decode(const FProperty* Property, TConstArrayView<uint8>& Input, void* Value);
int32 Encode(const FProperty* Property, void* Value, void* Output);
}
