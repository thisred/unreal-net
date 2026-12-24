#pragma once

#include "CoreMinimal.h"

namespace OrbitNative
{
int32 CDECL ReadMapPackageName(uint32 Mount, TCHAR* Out, int32 Capacity);
int32 CDECL ConnectToServer(uint64 Key, const uint8* Address, int32 Size, int32 Port);
int32 CDECL MountIoStoreChunk(uint32 Mount, const TCHAR* Path, int32 Length);
int32 CDECL OpenGameLevel(uint32 Mount, const TCHAR* Map, int32 Length, const TCHAR* GameMode, int32 ModeLength);
}
