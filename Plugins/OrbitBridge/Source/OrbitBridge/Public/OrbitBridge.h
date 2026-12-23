#pragma once
#include "CoreMinimal.h"

class UWidgetTree;

class ORBITBRIDGE_API FOrbitBridge
{
  public:
    static uint32 Mount(UWidgetTree* Tree, FString& Error);
    static void Unmount(uint32 Id);
    static bool HasPanel();
    static bool ReloadWorld(int32 Version, FString& Error);
    static int32 Result(uint32 Id, FString& Error);
};
