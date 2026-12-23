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
#if WITH_EDITOR
    DECLARE_DELEGATE_RetVal_OneParam(UClass*, FEditorActorResolver, const FString&);
    static FEditorActorResolver& EditorActorResolver();
#endif
    static int32 Result(uint32 Id, FString& Error);
};
