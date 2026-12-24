#pragma once

#include "CoreMinimal.h"

namespace OrbitNative
{
int32 CDECL HasLaunchFlag(uint32 Mount, const TCHAR* Flag, int32 Length, uint8* Out);
int32 CDECL GetSavedDirectory(uint32 Mount, TCHAR* Out, int32 Capacity);
int32 CDECL RequestGameScreenshot(uint32 Mount, const TCHAR* Name, int32 Length);
int32 CDECL SendPlayerKey(uint64 Key, const TCHAR* Name, int32 Length, uint8 Down);
int32 CDECL RequestGameExit(uint32 Mount, uint8 Status);
}
