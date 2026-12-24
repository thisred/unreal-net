#include "OrbitInput.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "OrbitActors.h"

namespace OrbitNative
{
static int32 LocalController(uint32 Mount, int32 Index, APlayerController*& Controller)
{
    UWorld* World = ResolveWorld(Mount);
    if (!World)
        return -1;
    if (Index < 0)
        return -2;
    Controller = UGameplayStatics::GetPlayerController(World, Index);
    return IsValid(Controller) && !Controller->IsActorBeingDestroyed() && Controller->IsLocalController() ? 0 : 1;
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
        APawn* Pawn = Controller->GetPawn();
        if (!IsValid(Pawn) || Pawn->IsActorBeingDestroyed())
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
    APawn* Pawn = Controller->GetPawn();
    if (!IsValid(Pawn) || Pawn->IsActorBeingDestroyed())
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
    APawn* Pawn = Controller->GetPawn();
    if (!IsValid(Pawn) || Pawn->IsActorBeingDestroyed())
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
