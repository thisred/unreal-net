#pragma once
#include "CoreMinimal.h"

class AActor;
class UWidgetTree;
class UWorld;

class ORBITBRIDGE_API FOrbitBridge
{
  public:
    static uint32 Mount(UWidgetTree* Tree, FString& Error);
    static void Unmount(uint32 Id);
    static bool HasPanel();
    static bool ReloadWorld(int32 Version, FString& Error, UWorld* ExpectedWorld = nullptr);
    // Type pins may reference abstract classes. Never consult the spawn factories or editor resolvers here.
    static UClass* FindNativeReferenceClass(const FString& ManagedType);
#if WITH_EDITOR
    static UClass* FindAssetReferenceClass(const FString& Type);
    // Returns 1 while compiling, 0 when applied, 2 for no changes, 3 for an edit
    // requiring a full build (no delta applied), and a negative value on failure.
    static int32 UpdateMethods(UWorld* World, bool bPoll, FString& Error);
    DECLARE_DELEGATE_RetVal_OneParam(UClass*, FEditorActorResolver, const FString&);
    static FEditorActorResolver& EditorActorResolver();
    DECLARE_DELEGATE_TwoParams(FEditorActorPreview, AActor*, const FString&);
    static FEditorActorPreview& EditorActorPreview();
    // Start with the prepared managed names. The active editor layout may replace or clear either role.
    DECLARE_DELEGATE_TwoParams(FEditorPlayerDefaults, FString&, FString&);
    static FEditorPlayerDefaults& EditorPlayerDefaults();
    DECLARE_DELEGATE_RetVal_OneParam(UClass*, FEditorComponentResolver, const FString&);
    static FEditorComponentResolver& EditorComponentResolver();
    DECLARE_DELEGATE_RetVal_OneParam(UClass*, FEditorObjectResolver, const FString&);
    static FEditorObjectResolver& EditorObjectResolver();
#endif
    static int32 Result(uint32 Id, FString& Error);
};
