#include "OrbitAsync.h"
#include "Engine/AssetManager.h"
#include "Engine/Engine.h"
#include "Engine/LatentActionManager.h"
#include "Engine/World.h"

void UOrbitLatentCallback::Cancel()
{
    if (!bDone)
        if (UWorld* World = GetWorld(); IsValid(World) && !World->bIsTearingDown)
            World->GetLatentActionManager().RemoveActionsForObject(this);
    bDone = true;
}

UOrbitAsyncAsset* UOrbitAsyncAsset::PreloadPrimaryAsset(UObject* WorldContextObject, FPrimaryAssetId Id)
{
    UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull);
    if (!IsValid(World) || World->bIsTearingDown) return nullptr;
    auto* Node = NewObject<UOrbitAsyncAsset>();
    Node->OwnerWorld = World;
    Node->AssetId = Id;
    Node->RegisterWithGameInstance(World);
    return Node;
}

void UOrbitAsyncAsset::Activate()
{
    if (bStarted || bFinished) return;
    bStarted = true;
    if (OwnerWorld.IsValid() && AssetId.IsValid() && UAssetManager::IsInitialized())
    {
        Handle = UAssetManager::Get().PreloadPrimaryAssets({AssetId}, {}, false,
            FStreamableDelegate::CreateUObject(this, &UOrbitAsyncAsset::Finish));
    }
    if (!Handle) Finish();
}

void UOrbitAsyncAsset::Finish()
{
    if (bFinished) return;
    bFinished = true;
    if (OwnerWorld.IsValid() && !OwnerWorld->bIsTearingDown)
    {
        if (AssetId.IsValid() && UAssetManager::IsInitialized())
            Result = UAssetManager::Get().GetPrimaryAssetObject(AssetId);
        if (IsValid(Result)) Completed.Broadcast(Result);
        else Failed.Broadcast(nullptr);
    }
    Handle.Reset();
    SetReadyToDestroy();
}

void UOrbitAsyncAsset::Cancel()
{
    if (bFinished) return;
    bFinished = true;
    if (Handle && Handle->IsActive()) Handle->CancelHandle();
    Handle.Reset();
    SetReadyToDestroy();
}

void UOrbitAsyncAsset::BeginDestroy()
{
    if (Handle && Handle->IsActive()) Handle->CancelHandle();
    Handle.Reset();
    Super::BeginDestroy();
}
