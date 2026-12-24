#include "OrbitInput.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "EnhancedInputComponent.h"
#include "EnhancedPlayerInput.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "OrbitActors.h"
#include "UObject/StrongObjectPtr.h"

namespace OrbitNative
{
int32 LocalController(uint32 Mount, int32 Index, APlayerController*& Controller)
{
    UWorld* World = ResolveWorld(Mount);
    if (!World)
        return -1;
    if (Index < 0)
        return -2;
    Controller = UGameplayStatics::GetPlayerController(World, Index);
    // A local player can still refer to the previous world's controller during travel.
    return IsValid(Controller) && Controller->GetWorld() == World && !Controller->IsActorBeingDestroyed() &&
                   Controller->IsLocalController() ? 0 : 1;
}

static APawn* CurrentPawn(APlayerController* Controller)
{
    APawn* Pawn = Controller->GetPawn();
    return IsValid(Pawn) && !Pawn->IsActorBeingDestroyed() && Pawn->GetWorld() == Controller->GetWorld() ? Pawn : nullptr;
}

int32 LoadInputAsset(const TCHAR* Name, int32 Length, UClass* AssetClass, UObject*& Out)
{
    Out = nullptr;
    int32 NullIndex;
    if (!IsInGameThread() || !AssetClass || !Name || Length <= 0 || Length >= NAME_SIZE ||
        FStringView(Name, Length).FindChar(0, NullIndex))
        return -2;
    const FString Path(Length, Name);
    FString Package, Asset;
    if (!Path.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) || !Path.Split(TEXT("."), &Package, &Asset) ||
        !FPackageName::IsValidObjectPath(Path) || !Asset.Equals(FPackageName::GetShortName(Package), ESearchCase::CaseSensitive))
        return -2;

    // A runtime action in a loaded package might never have existed on disk.
    Out = StaticFindObject(AssetClass, nullptr, Path);
    if (!Out && FPackageName::DoesPackageExist(Package))
        Out = StaticLoadObject(AssetClass, nullptr, Path, {}, LOAD_NoWarn | LOAD_Quiet | LOAD_NoRedirects);
    return IsValid(Out) && Out->IsA(AssetClass) ? 0 : 2;
}

namespace
{
struct FOrbitActionBinding
{
    uint32 Mount;
    TWeakObjectPtr<UEnhancedInputComponent> Component;
    uint32 Handle;
    // Enhanced Input bindings themselves only hold weak references to the action.
    TStrongObjectPtr<UInputAction> LoadedAsset;

    void Remove() const
    {
        if (UEnhancedInputComponent* Input = Component.Get(); Input && !Input->IsBeingDestroyed())
            Input->RemoveBindingByHandle(Handle);
    }
};

TMap<TTuple<uint32, uint64>, FOrbitActionBinding> InputBindings;

bool IsActionStage(ETriggerEvent Stage)
{
    return Stage == ETriggerEvent::Started || Stage == ETriggerEvent::Triggered || Stage == ETriggerEvent::Ongoing ||
           Stage == ETriggerEvent::Completed || Stage == ETriggerEvent::Canceled;
}

UInputComponent* ReadyInputComponent(AActor* Owner)
{
    if (!IsValid(Owner) || Owner->IsActorBeingDestroyed())
        return nullptr;
    UInputComponent* Input = Owner->InputComponent;
    return IsValid(Input) && Input->IsRegistered() && !Input->IsBeingDestroyed() ? Input : nullptr;
}

// The same action often has multiple trigger stages and a Blueprint value binding.
// Refuse a short name only when it identifies distinct actions.
int32 FindBoundAction(FName Name, UEnhancedInputComponent* Controller, UEnhancedInputComponent* Pawn,
                      const UInputAction*& Action)
{
    if (Name.IsNone())
        return 2;
    auto Match = [&](const UInputAction* Candidate)
    {
        if (!IsValid(Candidate) || Candidate->GetFName() != Name)
            return true;
        if (Action && Action != Candidate)
            return false;
        Action = Candidate;
        return true;
    };
    for (const auto* Input : {Controller, Pawn})
    {
        if (!Input)
            continue;
        for (const auto& Binding : Input->GetActionEventBindings())
            if (!Match(Binding->GetAction()))
                return -3;
        for (const auto& Binding : Input->GetActionValueBindings())
            if (!Match(Binding.GetAction()))
                return -3;
    }
    return Action ? 0 : 2;
}
} // namespace

int32 CDECL BindInputAction(uint32 Mount, int32 Index, const TCHAR* Name, int32 Length, uint8 Stage, uint64 Token,
                            FOrbitActionSink Sink)
{
    const auto Trigger = static_cast<ETriggerEvent>(Stage);
    int32 NullIndex;
    if (!Sink || !Token || !IsActionStage(Trigger) || !Name || Length <= 0 || Length >= NAME_SIZE ||
        FStringView(Name, Length).FindChar(0, NullIndex))
        return -2;
    APlayerController* Controller;
    if (const int32 Status = LocalController(Mount, Index, Controller))
        return Status;

    UObject* Asset = nullptr;
    if (*Name == TEXT('/'))
    {
        if (const int32 Status = LoadInputAsset(Name, Length, UInputAction::StaticClass(), Asset))
            return Status;
        if (const int32 Status = LocalController(Mount, Index, Controller))
            return Status;
    }
    else if (!FName::IsValidXName(FStringView(Name, Length), INVALID_OBJECTNAME_CHARACTERS TEXT("\\")))
        return -2;

    if (InputBindings.Contains(MakeTuple(Mount, Token)))
        return -2;
    if (!IsValid(Controller->PlayerInput))
        return 1;
    if (!Controller->PlayerInput->IsA<UEnhancedPlayerInput>())
        return -4;
    UInputComponent* PCInput = ReadyInputComponent(Controller);
    UInputComponent* PawnInput = ReadyInputComponent(CurrentPawn(Controller));
    auto* PCEnhanced = Cast<UEnhancedInputComponent>(PCInput);
    auto* PawnEnhanced = Cast<UEnhancedInputComponent>(PawnInput);
    UEnhancedInputComponent* Target = PCEnhanced ? PCEnhanced : PawnEnhanced;
    if (!Target)
        return PCInput || PawnInput ? -4 : 1;

    UInputAction* LoadedAction = Cast<UInputAction>(Asset);
    const UInputAction* Action = LoadedAction;
    if (!Action)
    {
        const FName ShortName(Length, Name, FNAME_Find);
        if (const int32 Status = FindBoundAction(ShortName, PCEnhanced, PawnEnhanced, Action))
            return Status;
    }

    // The token identifies the bound stage. Even Started can report Triggered in the
    // instance when both events occur together. The sink queues a copy, never user code.
    const auto& Binding = Target->BindActionInstanceLambda(Action, Trigger,
        [Mount, Token, Sink](const FInputActionInstance& Instance)
        {
            // UE clones delegates before dispatch, so removal alone cannot revoke an in-flight copy.
            if (!IsInGameThread())
                return;
            FOrbitMountScope Scope(Mount);
            if (!ResolveWorld(Mount) || !InputBindings.Contains(MakeTuple(Mount, Token)))
                return;
            const FInputActionValue Value = Instance.GetValue();
            const FVector Axis = Value.Get<FVector>();
            Sink(Mount, Token, Axis.X, Axis.Y, Axis.Z, static_cast<uint8>(Value.GetValueType()));
        });
    InputBindings.Add(MakeTuple(Mount, Token), FOrbitActionBinding{Mount, Target, Binding.GetHandle(), TStrongObjectPtr<UInputAction>(LoadedAction)});
    return 0;
}

int32 CDECL UnbindInputAction(uint32 Mount, uint64 Token)
{
    if (!IsInGameThread() || !Mount || !Token)
        return -2;
    if (!FOrbitMountScope::Allows(Mount))
        return -1;
    if (const FOrbitActionBinding* Binding = InputBindings.Find(MakeTuple(Mount, Token)))
    {
        // ResolveWorld already rejects a tearing-down world. Release its bindings anyway.
        if (Binding->Mount != Mount)
            return -1;
        Binding->Remove();
        InputBindings.Remove(MakeTuple(Mount, Token));
    }
    return 0;
}

void ClearInputActions(uint32 Mount)
{
    for (auto It = InputBindings.CreateIterator(); It; ++It)
    {
        if (It.Value().Mount == Mount)
        {
            It.Value().Remove();
            It.RemoveCurrent();
        }
    }
}

int32 CDECL ReadInputKey(uint32 Mount, int32 Index, const TCHAR* Name, int32 Length, uint8* Flags, float* Value)
{
    APlayerController* Controller;
    const int32 Status = LocalController(Mount, Index, Controller);
    if (Status < 0)
        return Status;
    int32 NullIndex;
    if (!Flags || !Value || !Name || Length <= 0 || Length >= NAME_SIZE || FStringView(Name, Length).FindChar(0, NullIndex))
        return -2;
    // Never intern arbitrary user input as a permanent Unreal name.
    const FKey Key(FName(Length, Name, FNAME_Find));
    if (!Key.IsValid())
        return -2;
    if (Status)
        return Status;
    *Flags = (Controller->IsInputKeyDown(Key) ? 1 : 0) |
             (Controller->WasInputKeyJustPressed(Key) ? 2 : 0) |
             (Controller->WasInputKeyJustReleased(Key) ? 4 : 0);
    *Value = Key == EKeys::AnyKey ? 0.f : Controller->GetInputAnalogKeyState(Key);
    return 0;
}

int32 CDECL ReadPlayerView(uint32 Mount, int32 Index, FOrbitVector* Location, double* Rotation)
{
    if (!Location || !Rotation)
        return -2;
    APlayerController* Controller;
    if (const int32 Status = LocalController(Mount, Index, Controller))
        return Status;
    FVector Eye = FVector::ZeroVector;
    FRotator Aim = FRotator::ZeroRotator;
    // Before the first camera update GetPlayerViewPoint may return the pawn's origin.
    const APlayerCameraManager* Camera = Controller->PlayerCameraManager;
    if (!IsValid(Camera) || Camera->GetCameraCacheTime() <= 0.f)
    {
        APawn* Pawn = CurrentPawn(Controller);
        if (!Pawn)
            return 1;
        Pawn->GetActorEyesViewPoint(Eye, Aim);
    }
    else
        Controller->GetPlayerViewPoint(Eye, Aim);
    *Location = FromVector(Eye);
    Rotation[0] = Aim.Pitch;
    Rotation[1] = Aim.Yaw;
    Rotation[2] = Aim.Roll;
    return 0;
}

int32 CDECL GetPlayerPawn(uint32 Mount, int32 Index, uint64* Key, uint8* Grounded)
{
    if (!Key || !Grounded)
        return -2;
    APlayerController* Controller;
    if (const int32 Status = LocalController(Mount, Index, Controller))
        return Status;
    APawn* Pawn = CurrentPawn(Controller);
    if (!Pawn)
        return 1;
    *Key = BorrowActor(Pawn);
    const UPawnMovementComponent* Movement = Pawn->GetMovementComponent();
    *Grounded = IsValid(Movement) && Movement->IsMovingOnGround();
    return *Key ? 0 : -1;
}

int32 CDECL AddMovementInput(uint32 Mount, int32 Index, const FOrbitVector* Direction, float Scale)
{
    if (!Direction || !FMath::IsFinite(Scale) || !FMath::IsFinite(Direction->X) ||
        !FMath::IsFinite(Direction->Y) || !FMath::IsFinite(Direction->Z))
        return -2;
    APlayerController* Controller;
    if (const int32 Status = LocalController(Mount, Index, Controller))
        return Status;
    APawn* Pawn = CurrentPawn(Controller);
    if (!Pawn)
        return 1;
    Pawn->AddMovementInput(ToVector(*Direction), Scale);
    return 0;
}

int32 CDECL AddLookInput(uint32 Mount, int32 Index, float Yaw, float Pitch)
{
    if (!FMath::IsFinite(Yaw) || !FMath::IsFinite(Pitch))
        return -2;
    APlayerController* Controller;
    if (const int32 Status = LocalController(Mount, Index, Controller))
        return Status;
    Controller->AddYawInput(Yaw);
    Controller->AddPitchInput(Pitch);
    return 0;
}
} // namespace OrbitNative
