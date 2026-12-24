#pragma once

#include "CoreMinimal.h"

namespace OrbitNative
{
struct FOrbitVector;

// 1 means the local player or requested pawn isn't ready yet. Negative codes are errors.
int32 CDECL ReadInputKey(uint32 Mount, int32 Index, const TCHAR* Name, int32 Length, uint8* Flags, float* Value);
int32 CDECL ReadPlayerView(uint32 Mount, int32 Index, FOrbitVector* Location, double* Rotation);
int32 CDECL GetPlayerPawn(uint32 Mount, int32 Index, uint64* Key, uint8* Grounded);
int32 CDECL AddMovementInput(uint32 Mount, int32 Index, const FOrbitVector* Direction, float Scale);
int32 CDECL AddLookInput(uint32 Mount, int32 Index, float Yaw, float Pitch);
} // namespace OrbitNative
