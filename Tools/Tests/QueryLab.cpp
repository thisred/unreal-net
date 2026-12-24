// Test-only replacement for the disposable QueryLab primary game module.
#include "Modules/ModuleManager.h"

#include "Engine/World.h"
#include "EnhancedInputComponent.h"
#include "EnhancedPlayerInput.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

class FQueryLabModule final : public FDefaultGameModuleImpl
{
public:
    void StartupModule() override
    {
        Tick = FWorldDelegates::OnWorldTickStart.AddRaw(this, &FQueryLabModule::Inject);
    }

    void ShutdownModule() override
    {
        FWorldDelegates::OnWorldTickStart.Remove(Tick);
        Context.Reset();
        Action.Reset();
    }

private:
    FDelegateHandle Tick;
    TWeakObjectPtr<UEnhancedInputComponent> Bound;
    // Value bindings hold weak action references. Keep both in-memory assets alive across GC and DLL swaps.
    TStrongObjectPtr<UInputAction> Action;
    TStrongObjectPtr<UInputMappingContext> Context;
    uint32 Phase = 0;

    void Inject(UWorld* World, ELevelTick, float)
    {
        if (!World || !World->IsGameWorld() || World->bIsTearingDown)
            return;
        APlayerController* Player = World->GetFirstPlayerController();
        if (!IsValid(Player) || !Player->IsLocalController())
            return;
        auto* Input = Cast<UEnhancedPlayerInput>(Player->PlayerInput);
        auto* Component = Cast<UEnhancedInputComponent>(Player->InputComponent);
        if (!IsValid(Input) || !IsValid(Component))
            return;

        if (!Action.IsValid())
        {
            Action.Reset(NewObject<UInputAction>(CreatePackage(TEXT("/Game/OrbitTests/IA_OrbitProbe")),
                TEXT("IA_OrbitProbe"), RF_Public | RF_Standalone));
            Action->ValueType = EInputActionValueType::Axis2D;
            Context.Reset(NewObject<UInputMappingContext>(CreatePackage(TEXT("/Game/OrbitTests/IMC_OrbitProbe")),
                TEXT("IMC_OrbitProbe"), RF_Public | RF_Standalone));
        }
        if (Bound.Get() != Component)
        {
            Component->BindActionValue(Action.Get());
            Bound = Component;
            Phase = 0;
        }
        // The first frame without reinjection produces a real UE release and Completed transition.
        if (Phase++ % 8 < 4)
            Input->InjectInputForAction(Action.Get(), FInputActionValue(FVector2D(0.25, 0.75)));
    }
};

IMPLEMENT_PRIMARY_GAME_MODULE(FQueryLabModule, QueryLab, "QueryLab");
