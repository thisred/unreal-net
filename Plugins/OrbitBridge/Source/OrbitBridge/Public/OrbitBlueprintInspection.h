#pragma once
#include "CoreMinimal.h"

#if WITH_EDITOR
namespace OrbitNative::BlueprintProxy
{
ORBITBRIDGE_API FString InspectType(const FProperty& Field, bool bNativeField = false);
ORBITBRIDGE_API bool Accessible(const FProperty& Field, bool bWrite);
ORBITBRIDGE_API bool Callable(const UFunction* Function, bool bLibrary);
}
#endif
