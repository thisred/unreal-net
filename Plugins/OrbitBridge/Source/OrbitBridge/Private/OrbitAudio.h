#pragma once

#include "CoreMinimal.h"

namespace OrbitNative
{
int32 CDECL PlaySound2D(uint32 Mount, uint64 SoundKey, float Volume, float Pitch, float StartTime,
                        uint8 IsUISound, uint64 OwnerKey);
}
