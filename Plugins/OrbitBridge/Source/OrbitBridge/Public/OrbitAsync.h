#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintAsyncActionBase.h"
#include "UObject/PrimaryAssetId.h"
#include "OrbitAsync.generated.h"

struct FStreamableHandle;

// A separate callback target per invocation prevents UUID collisions and cross-cancellation.
UCLASS(Transient, NotBlueprintable)
class ORBITBRIDGE_API UOrbitLatentCallback final : public UObject
{
    GENERATED_BODY()
  public:
    UFUNCTION()
    void Resume(int32 Linkage) { if (Linkage == 0) bDone = true; }
    bool bDone = false;
    void Cancel();
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOrbitAssetResult, UObject*, Asset);

UCLASS(Transient)
class ORBITBRIDGE_API UOrbitAsyncAsset final : public UBlueprintAsyncActionBase
{
    GENERATED_BODY()
  public:
    /** Preload a primary asset. Retain the result in a UE property to keep it after completion. */
    UFUNCTION(BlueprintCallable, Category="UnrealNet|Assets", meta=(BlueprintInternalUseOnly="true", WorldContext="WorldContextObject"))
    static UOrbitAsyncAsset* PreloadPrimaryAsset(UObject* WorldContextObject, FPrimaryAssetId Id);

    UPROPERTY(BlueprintAssignable)
    FOrbitAssetResult Completed;
    UPROPERTY(BlueprintAssignable)
    FOrbitAssetResult Failed;

    virtual void Activate() override;
    virtual void BeginDestroy() override;
    void Cancel();
    bool IsFinished() const { return bFinished; }
    UObject* GetResult() const { return Result; }

  private:
    FPrimaryAssetId AssetId;
    TSharedPtr<FStreamableHandle> Handle;
    TWeakObjectPtr<UWorld> OwnerWorld;
    UPROPERTY(Transient)
    TObjectPtr<UObject> Result;
    bool bStarted = false;
    bool bFinished = false;
    void Finish();
};
