#pragma once
#include "CoreMinimal.h"

using FOrbitFunction = UPTRINT;
using FOrbitEntry = int32(CDECL*)(int32 Operation, uint32 Mount, int32 Widget, uint64 Schema,
                                  const FOrbitFunction* Table, int32 Count, TCHAR* Error, int32 Capacity);

FOrbitEntry LoadOrbitHost(FString& Error);
