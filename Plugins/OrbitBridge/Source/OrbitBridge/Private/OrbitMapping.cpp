#include "OrbitMapping.h"

#include "Engine/LocalPlayer.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "GameFramework/PlayerController.h"
#include "InputMappingContext.h"
#include "OrbitInput.h"

namespace OrbitNative
{
namespace
{
// The active subsystem retains the context. Multiple scripts (including both sides of a hot
// reload) can share one mapping without disturbing contexts previously installed by the game.
struct FMappingLease
{
    uint32 Mount;
    TWeakObjectPtr<UEnhancedInputLocalPlayerSubsystem> System;
    TWeakObjectPtr<UInputMappingContext> Context;
    int32 Priority;
    bool bOwned;
};

TMap<uint64, FMappingLease> MappingLeases;
}

int32 CDECL AddInputMapping(uint32 Mount, int32 Index, const TCHAR* Name, int32 Length, int32 Priority, uint64 Token)
{
    APlayerController* Controller;
    if (const int32 Status = LocalController(Mount, Index, Controller))
        return Status;
    if (!Token || MappingLeases.Contains(Token))
        return -2;
    UObject* Object = nullptr;
    if (const int32 Status = LoadInputAsset(Name, Length, UInputMappingContext::StaticClass(), Object))
        return Status;
    if (const int32 Status = LocalController(Mount, Index, Controller))
        return Status;
    auto* Context = Cast<UInputMappingContext>(Object);
    if (!IsValid(Context))
        return 2;
    if (!Controller->PlayerInput || !Controller->GetLocalPlayer())
        return 1;
    auto* System = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(Controller->GetLocalPlayer());
    if (!IsValid(System) || !Cast<UEnhancedPlayerInput>(Controller->PlayerInput))
        return -4;

    int32 Existing = 0;
    const bool bApplied = System->HasMappingContext(Context, Existing);
    if (bApplied && Existing != Priority)
        return -3;
    bool bOwned = !bApplied;
    for (const auto& Pair : MappingLeases)
    {
        const auto& Other = Pair.Value;
        if (Other.System.Get() == System && Other.Context.Get() == Context)
        {
            if (Priority != Other.Priority)
                return -3;
            bOwned |= Other.bOwned;
        }
    }
    MappingLeases.Add(Token, FMappingLease{Mount, System, Context, Priority, bOwned});
    if (!bApplied)
        System->AddMappingContext(Context, Priority);
    return 0;
}

int32 CDECL RemoveInputMapping(uint32 Mount, uint64 Token)
{
    if (!IsInGameThread())
        return -1;
    const auto* Found = MappingLeases.Find(Token);
    if (!Found)
        return 0;
    if (Found->Mount != Mount)
        return -1;
    const auto Lease = *Found;
    MappingLeases.Remove(Token);
    if (!Lease.bOwned || !Lease.Context.IsValid() || !Lease.System.IsValid())
        return 0;
    for (const auto& Pair : MappingLeases)
        if (Pair.Value.System == Lease.System && Pair.Value.Context == Lease.Context)
            return 0;
    int32 Current = 0;
    if (Lease.System->HasMappingContext(Lease.Context.Get(), Current) && Current == Lease.Priority)
        Lease.System->RemoveMappingContext(Lease.Context.Get());
    return 0;
}

void ClearInputMappings()
{
    while (MappingLeases.Num())
    {
        const auto It = MappingLeases.CreateConstIterator();
        RemoveInputMapping(It.Value().Mount, It.Key());
    }
}
} // namespace OrbitNative
