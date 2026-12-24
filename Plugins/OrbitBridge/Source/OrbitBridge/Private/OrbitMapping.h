#pragma once

#include "CoreMinimal.h"

namespace OrbitNative
{
int32 CDECL AddInputMapping(uint32 Mount, int32 Index, const TCHAR* Name, int32 Length, int32 Priority, uint64 Token);
int32 CDECL RemoveInputMapping(uint32 Mount, uint64 Token);
void ClearInputMappings();
} // namespace OrbitNative
