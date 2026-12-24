#pragma once

#include "CoreMinimal.h"

namespace OrbitNative
{
struct FOrbitMappedKey
{
    int32 Offset, Length, Modifiers;
};
int32 CDECL AddRuntimeInputMapping(uint32 Mount, int32 Index, const TCHAR* Text, int32 Length, int32 NameLength,
    const FOrbitMappedKey* Keys, int32 Count, int32 Priority, uint8 Type, uint8 Forward, uint8 Cumulative,
    float Scale, uint64 Token);
int32 CDECL SetControllerInput(uint64 Key, uint8 Mode, uint8 Value);
int32 CDECL AddInputMapping(uint32 Mount, int32 Index, const TCHAR* Name, int32 Length, int32 Priority, uint64 Token);
int32 CDECL RemoveInputMapping(uint32 Mount, uint64 Token);
void ClearInputMappings(uint32 Mount);
} // namespace OrbitNative
