#pragma once
#include "CoreMinimal.h"

namespace OrbitNative::BlueprintProxy
{
ORBITBRIDGE_API FString ValueLayout(const UObject* Value, TSet<FName>* Dependencies = nullptr);
#if WITH_EDITOR
ORBITBRIDGE_API FString InspectType(const FProperty& Field, bool bNativeField = false);
ORBITBRIDGE_API bool Accessible(const FProperty& Field, bool bWrite);
ORBITBRIDGE_API bool Callable(const UFunction* Function, bool bLibrary);
#endif
}
