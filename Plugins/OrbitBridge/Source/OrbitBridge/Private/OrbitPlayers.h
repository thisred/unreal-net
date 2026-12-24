#pragma once

#include "CoreMinimal.h"

namespace OrbitNative
{
struct FOrbitVector;

int32 CDECL PlayerActorKind(uint64 Key, uint8* Out);
int32 CDECL ReadLocalController(uint32 Mount, int32 Index, uint64* Out);
int32 CDECL ReadPossession(uint64 Key, uint64* Out);
int32 CDECL ChangePossession(uint64 Key, uint64 PawnKey, uint8* Out);
int32 CDECL ReadControlRotation(uint64 Key, FOrbitVector* Out);
int32 CDECL WriteControlRotation(uint64 Key, const FOrbitVector* Rotation);
int32 CDECL AddActorLookInput(uint64 Key, float Yaw, float Pitch);
int32 CDECL ReadPawnControl(uint64 Key, uint8* Out);
int32 CDECL AddPawnMovementInput(uint64 Key, const FOrbitVector* Direction, float Scale, uint8 Force);
int32 CDECL CharacterBody(uint64 Key, uint8 Part, uint64* Out);
int32 CDECL CharacterCanJump(uint64 Key, uint8* Out);
int32 CDECL CharacterJump(uint64 Key, uint8 Pressed);
int32 CDECL CharacterLaunch(uint64 Key, const FOrbitVector* Velocity, uint8 OverrideXY, uint8 OverrideZ);
int32 CDECL ReadCharacterMovementState(uint64 Key, uint8* Out);
int32 CDECL CharacterMaxWalkSpeed(uint64 Key, uint8 Write, float* Value);
int32 CDECL CharacterJumpZVelocity(uint64 Key, uint8 Write, float* Value);
} // namespace OrbitNative
