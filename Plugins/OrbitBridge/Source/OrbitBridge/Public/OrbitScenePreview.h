#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "OrbitScenePreview.generated.h"

/** Preview managed layouts in an editor world without launching the game host. */
UCLASS()
class ORBITBRIDGE_API UOrbitScenePreview : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
  public:
    /** Use the file stem of Intermediate/UnrealNet/<Name>.preview in a Blueprint construction script. */
    UFUNCTION(BlueprintCallable, Category = "Unreal .NET|Editor", meta = (DefaultToSelf = "Owner"))
    static bool BuildScenePreview(AActor* Owner, const FString& Name, float LightScale = 1.f);

    /** Remove only the transient components built by BuildScenePreview, including PIE duplicates. */
    UFUNCTION(BlueprintCallable, Category = "Unreal .NET|Editor", meta = (DefaultToSelf = "Owner"))
    static void ClearScenePreview(AActor* Owner);
};
