#include "OrbitMapping.h"

#include "Engine/LocalPlayer.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "GameFramework/PlayerController.h"
#include "InputMappingContext.h"
#include "OrbitInput.h"
#include "OrbitActors.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "EnhancedInputComponent.h"
#include "InputAction.h"
#include "InputModifiers.h"
#include "Kismet/KismetSystemLibrary.h"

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
    TWeakObjectPtr<UEnhancedInputComponent> Input = nullptr;
    uint32 Handle = 0;
};

TMap<TTuple<uint32, uint64>, FMappingLease> MappingLeases;
}

int32 CDECL AddInputMapping(uint32 Mount, int32 Index, const TCHAR* Name, int32 Length, int32 Priority, uint64 Token)
{
    APlayerController* Controller;
    if (const int32 Status = LocalController(Mount, Index, Controller))
        return Status;
    if (!Token || MappingLeases.Contains(MakeTuple(Mount, Token)))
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
    MappingLeases.Add(MakeTuple(Mount, Token), FMappingLease{Mount, System, Context, Priority, bOwned});
    if (!bApplied)
        System->AddMappingContext(Context, Priority);
    return 0;
}

int32 CDECL SetControllerInput(uint64 Key, uint8 Mode, uint8 Value)
{
    auto* PC = Cast<APlayerController>(ResolveActor(Key));
    if (!PC) return -1;
    if (Value > 1) return -2;
    switch (Mode)
    {
        case 0:
            if (!PC->IsLocalController()) return -2;
            PC->SetShowMouseCursor(Value != 0);
            PC->SetInputMode(FInputModeGameOnly());
            break;
        case 1: PC->SetIgnoreMoveInput(Value != 0); break;
        case 2: PC->SetIgnoreLookInput(Value != 0); break;
        case 3:
            if (!PC->IsLocalController()) return -2;
            PC->SetShowMouseCursor(Value != 0);
            PC->SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
            break;
        default: return -2;
    }
    return 0;
}

int32 CDECL AddRuntimeInputMapping(uint32 Mount, int32 Index, const TCHAR* Text, int32 Length, int32 NameLength,
    const FOrbitMappedKey* Keys, int32 Count, int32 Priority, uint8 Type, uint8 Forward, uint8 Cumulative,
    float Scale, uint64 Token)
{
    APlayerController* Controller;
    if (const int32 Status = LocalController(Mount, Index, Controller))
        return Status;
    int32 NullIndex;
    if (!Text || !Keys || !Token || MappingLeases.Contains(MakeTuple(Mount, Token)) || Length < 2 || Length > 65 * NAME_SIZE ||
        Count < 1 || Count > 64 || NameLength <= 0 || NameLength >= NAME_SIZE || NameLength >= Length ||
        Type > 3 || Forward > 3 || Cumulative > 1 || !FMath::IsFinite(Scale) ||
        ((Forward == 1 || Forward == 2) && Type != 2) || (Forward == 3 && Type != 0) ||
        FStringView(Text, Length).FindChar(0, NullIndex) ||
        !FName::IsValidXName(FStringView(Text, NameLength), INVALID_OBJECTNAME_CHARACTERS TEXT("\\")))
        return -2;
    if (!IsValid(Controller->PlayerInput) || !Controller->GetLocalPlayer()) return 1;
    auto* System = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(Controller->GetLocalPlayer());
    auto* Input = Cast<UEnhancedInputComponent>(Controller->InputComponent);
    if (!Input && Controller->GetPawn()) Input = Cast<UEnhancedInputComponent>(Controller->GetPawn()->InputComponent);
    if (!IsValid(System) || !Cast<UEnhancedPlayerInput>(Controller->PlayerInput)) return -4;
    if (!IsValid(Input) || !Input->IsRegistered() || Input->IsBeingDestroyed()) return 1;

    const FName ActionName(NameLength, Text);
    if (ActionName.IsNone()) return -2;
    auto* Context = NewObject<UInputMappingContext>(Controller, NAME_None, RF_Transient);
    auto* Action = NewObject<UInputAction>(Context, ActionName, RF_Transient);
    Action->ValueType = static_cast<EInputActionValueType>(Type);
    if (Cumulative) Action->AccumulationBehavior = EInputActionAccumulationBehavior::Cumulative;
    for (int32 I = 0; I < Count; ++I)
    {
        const auto& Spec = Keys[I];
        if (Spec.Offset < NameLength || Spec.Length <= 0 || Spec.Length >= NAME_SIZE ||
            Spec.Offset > Length - Spec.Length || (Spec.Modifiers & ~3)) return -2;
        const FKey Key(FName(Spec.Length, Text + Spec.Offset, FNAME_Find));
        if (!Key.IsValid()) return 2;
        auto& Mapping = Context->MapKey(Action, Key);
        if (Spec.Modifiers & 1) Mapping.Modifiers.Add(NewObject<UInputModifierNegate>(Context));
        if (Spec.Modifiers & 2) Mapping.Modifiers.Add(NewObject<UInputModifierSwizzleAxis>(Context));
    }

    // Also bind actions without native forwarding so BindInputAction can find them by name.
    const TWeakObjectPtr<APlayerController> Player(Controller);
    const ETriggerEvent Stage = Forward == 3 ? ETriggerEvent::Started : ETriggerEvent::Triggered;
    const auto& Binding = Input->BindActionInstanceLambda(Action, Stage,
        [Player, Token, Mount, Forward, Scale](const FInputActionInstance& Instance)
        {
            if (!IsInGameThread()) return;
            FOrbitMountScope Scope(Mount);
            auto* PC = Player.Get();
            if (!Forward || !PC || !MappingLeases.Contains(MakeTuple(Mount, Token)) || PC->GetWorld() != ResolveWorld(Mount)) return;
            if (Forward == 3)
            {
                if (PC->GetWorld() && PC->GetWorld()->WorldType != EWorldType::PIE)
                    UKismetSystemLibrary::QuitGame(PC, PC, EQuitPreference::Quit, false);
                return;
            }
            APawn* Pawn = PC->GetPawn();
            if (!IsValid(Pawn) || Pawn->IsActorBeingDestroyed()) return;
            const FVector2D Axis = Instance.GetValue().Get<FVector2D>() * Scale;
            if (Forward == 1)
            {
                Pawn->AddMovementInput(Pawn->GetActorForwardVector(), Axis.Y);
                Pawn->AddMovementInput(Pawn->GetActorRightVector(), Axis.X);
            }
            else
            {
                Pawn->AddControllerYawInput(Axis.X);
                Pawn->AddControllerPitchInput(Axis.Y);
            }
        });
    MappingLeases.Add(MakeTuple(Mount, Token), FMappingLease{Mount, System, Context, Priority, true, Input, Binding.GetHandle()});
    FModifyContextOptions Options;
    Options.bIgnoreAllPressedKeysUntilRelease = false;
    System->AddMappingContext(Context, Priority, Options);
    return 0;
}

int32 CDECL RemoveInputMapping(uint32 Mount, uint64 Token)
{
    if (!IsInGameThread() || !FOrbitMountScope::Allows(Mount))
        return -1;
    const auto* Found = MappingLeases.Find(MakeTuple(Mount, Token));
    if (!Found)
        return 0;
    if (Found->Mount != Mount)
        return -1;
    const auto Lease = *Found;
    MappingLeases.Remove(MakeTuple(Mount, Token));
    if (auto* Input = Lease.Input.Get(); Input && !Input->IsBeingDestroyed())
        Input->RemoveBindingByHandle(Lease.Handle);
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

void ClearInputMappings(uint32 Mount)
{
    // Removing a context can synchronously trigger input notifications.
    TArray<uint64, TInlineAllocator<8>> Tokens;
    for (const auto& Pair : MappingLeases)
        if (Pair.Value.Mount == Mount)
            Tokens.Add(Pair.Key.Get<1>());
    for (uint64 Token : Tokens)
        RemoveInputMapping(Mount, Token);
}
} // namespace OrbitNative
