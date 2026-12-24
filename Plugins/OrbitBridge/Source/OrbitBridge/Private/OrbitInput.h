#pragma once

#include "CoreMinimal.h"

class APlayerController;

namespace OrbitNative
{
struct FOrbitVector;

int32 LocalController(uint32 Mount, int32 Index, APlayerController*& Controller);
// Require a full /Game/.../Asset.Asset path. Recheck the mount after synchronous loading.
int32 LoadInputAsset(const TCHAR* Name, int32 Length, UClass* AssetClass, UObject*& Out);

using FOrbitActionSink = int32(CDECL*)(uint32 Mount, uint64 Token, double X, double Y, double Z, uint8 ValueType);
// One token per trigger event. 1: not ready, 2: not found, -3: ambiguous, -4: legacy input.
int32 CDECL BindInputAction(uint32 Mount, int32 Index, const TCHAR* Name, int32 Length, uint8 Stage, uint64 Token,
                            FOrbitActionSink Sink);
int32 CDECL UnbindInputAction(uint32 Mount, uint64 Token);
void ClearInputActions(uint32 Mount);

// 1 means the local player or requested pawn isn't ready yet. Negative codes are errors.
int32 CDECL ReadInputKey(uint32 Mount, int32 Index, const TCHAR* Name, int32 Length, uint8* Flags, float* Value);
int32 CDECL ReadPlayerView(uint32 Mount, int32 Index, FOrbitVector* Location, double* Rotation);
int32 CDECL GetPlayerPawn(uint32 Mount, int32 Index, uint64* Key, uint8* Grounded);
int32 CDECL AddMovementInput(uint32 Mount, int32 Index, const FOrbitVector* Direction, float Scale);
int32 CDECL AddLookInput(uint32 Mount, int32 Index, float Yaw, float Pitch);
} // namespace OrbitNative
