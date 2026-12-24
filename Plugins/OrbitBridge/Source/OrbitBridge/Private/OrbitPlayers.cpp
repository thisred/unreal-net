#include "OrbitPlayers.h"

#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "OrbitActors.h"
#include "OrbitInput.h"

namespace OrbitNative
{
// Determine the stable proxy type once, on a managed cache miss. Never cache a game DLL type.
int32 CDECL PlayerActorKind(uint64 Key, uint8* Out)
{
    AActor* Actor = ResolveActor(Key);
    if (!Actor || !Out)
        return -1;
    *Out = Actor->IsA<ACharacter>() ? 2 : Actor->IsA<APawn>() ? 1 : Actor->IsA<APlayerController>() ? 3 : 0;
    return 0;
}

int32 CDECL ReadLocalController(uint32 Mount, int32 Index, uint64* Out)
{
    if (!Out)
        return -2;
    APlayerController* Controller;
    if (const int32 Status = LocalController(Mount, Index, Controller))
        return Status;
    *Out = BorrowActor(Controller);
    return *Out ? 0 : -1;
}

int32 CDECL ReadPossession(uint64 Key, uint64* Out)
{
    AActor* Actor = ResolveActor(Key);
    if (!Actor || !Out)
        return -1;
    if (APawn* Pawn = Cast<APawn>(Actor))
        *Out = BorrowActor(Pawn->GetController());
    else if (APlayerController* PC = Cast<APlayerController>(Actor))
        *Out = BorrowActor(PC->GetPawn());
    else
        return -2;
    return 0;
}

int32 CDECL ChangePossession(uint64 Key, uint64 PawnKey, uint8* Out)
{
    auto* PC = Cast<APlayerController>(ResolveActor(Key));
    auto* Pawn = PawnKey ? Cast<APawn>(ResolveActor(PawnKey)) : nullptr;
    if (!PC || !Out || (PawnKey && !Pawn))
        return -1;
    if (!PC->HasAuthority())
        return -3;
    // Re-possessing the same pawn would tear down and rebuild its input component.
    if (PC->GetPawn() == Pawn && (!Pawn || Pawn->GetController() == PC))
    {
        *Out = 1;
        return 0;
    }
    if (Pawn)
        PC->Possess(Pawn);
    else
        PC->UnPossess();
    // Possession callbacks may synchronously destroy either actor or redirect possession.
    *Out = ResolveActor(Key) == PC && (!PawnKey || ResolveActor(PawnKey) == Pawn) && PC->GetPawn() == Pawn;
    return 0;
}

int32 CDECL ReadControlRotation(uint64 Key, FOrbitVector* Out)
{
    AActor* Actor = ResolveActor(Key);
    if (!Actor || !Out)
        return -1;
    FRotator Rotation;
    if (APawn* Pawn = Cast<APawn>(Actor))
        Rotation = Pawn->GetControlRotation();
    else if (APlayerController* PC = Cast<APlayerController>(Actor))
        Rotation = PC->GetControlRotation();
    else
        return -2;
    *Out = {Rotation.Pitch, Rotation.Yaw, Rotation.Roll};
    return 0;
}

int32 CDECL WriteControlRotation(uint64 Key, const FOrbitVector* Rotation)
{
    auto* PC = Cast<APlayerController>(ResolveActor(Key));
    if (!PC)
        return -1;
    if (!Rotation || ToVector(*Rotation).ContainsNaN())
        return -2;
    PC->SetControlRotation(FRotator(Rotation->X, Rotation->Y, Rotation->Z));
    return 0;
}

int32 CDECL AddActorLookInput(uint64 Key, float Yaw, float Pitch)
{
    AActor* Actor = ResolveActor(Key);
    if (!Actor)
        return -1;
    if (!FMath::IsFinite(Yaw) || !FMath::IsFinite(Pitch))
        return -2;
    if (APawn* Pawn = Cast<APawn>(Actor))
    {
        Pawn->AddControllerYawInput(Yaw);
        Pawn->AddControllerPitchInput(Pitch);
    }
    else if (APlayerController* PC = Cast<APlayerController>(Actor))
    {
        PC->AddYawInput(Yaw);
        PC->AddPitchInput(Pitch);
    }
    else
        return -2;
    return 0;
}

int32 CDECL ReadPawnControl(uint64 Key, uint8* Out)
{
    AActor* Actor = ResolveActor(Key);
    if (!Actor || !Out)
        return -1;
    if (APawn* Pawn = Cast<APawn>(Actor))
        *Out = (Pawn->IsLocallyControlled() ? 1 : 0) | (Pawn->IsPlayerControlled() ? 2 : 0);
    else if (APlayerController* PC = Cast<APlayerController>(Actor))
        *Out = PC->IsLocalController();
    else
        return -2;
    return 0;
}

int32 CDECL AddPawnMovementInput(uint64 Key, const FOrbitVector* Direction, float Scale, uint8 Force)
{
    auto* Pawn = Cast<APawn>(ResolveActor(Key));
    if (!Pawn)
        return -1;
    if (!Direction || ToVector(*Direction).ContainsNaN() || !FMath::IsFinite(Scale))
        return -2;
    Pawn->AddMovementInput(ToVector(*Direction), Scale, Force != 0);
    return 0;
}

int32 CDECL CharacterBody(uint64 Key, uint8 Part, uint64* Out)
{
    auto* Character = Cast<ACharacter>(ResolveActor(Key));
    if (!Character)
        return -1;
    switch (Part)
    {
    case 0: return TrackActorComponent(Character->GetCapsuleComponent(), Out);
    case 1: return TrackActorComponent(Character->GetMesh(), Out);
    case 2: return TrackActorComponent(Character->GetCharacterMovement(), Out);
    default: return -2;
    }
}

int32 CDECL CharacterCanJump(uint64 Key, uint8* Out)
{
    auto* Character = Cast<ACharacter>(ResolveActor(Key));
    if (!Character || !Out)
        return -1;
    *Out = Character->CanJump();
    return 0;
}

int32 CDECL CharacterJump(uint64 Key, uint8 Pressed)
{
    auto* Character = Cast<ACharacter>(ResolveActor(Key));
    if (!Character)
        return -1;
    if (Pressed)
        Character->Jump();
    else
        Character->StopJumping();
    return 0;
}

int32 CDECL CharacterLaunch(uint64 Key, const FOrbitVector* Velocity, uint8 OverrideXY, uint8 OverrideZ)
{
    auto* Character = Cast<ACharacter>(ResolveActor(Key));
    if (!Character)
        return -1;
    if (!Velocity || ToVector(*Velocity).ContainsNaN())
        return -2;
    Character->LaunchCharacter(ToVector(*Velocity), OverrideXY != 0, OverrideZ != 0);
    return 0;
}

static UCharacterMovementComponent* ResolveCharacterMovement(uint64 Key)
{
    const auto* Character = Cast<ACharacter>(ResolveActor(Key));
    auto* Movement = Character ? Character->GetCharacterMovement() : nullptr;
    return IsValid(Movement) && !Movement->IsBeingDestroyed() ? Movement : nullptr;
}

int32 CDECL ReadCharacterMovementState(uint64 Key, uint8* Out)
{
    auto* Movement = ResolveCharacterMovement(Key);
    if (!Movement || !Out)
        return -1;
    *Out = (Movement->IsMovingOnGround() ? 1 : 0) | (Movement->IsFalling() ? 2 : 0);
    return 0;
}

static int32 MovementSpeed(uint64 Key, uint8 Write, float* Value, float UCharacterMovementComponent::*Field)
{
    auto* Movement = ResolveCharacterMovement(Key);
    if (!Movement || !Value)
        return -1;
    if (Write)
    {
        if (!FMath::IsFinite(*Value) || *Value < 0.f)
            return -2;
        Movement->*Field = *Value;
    }
    else
        *Value = Movement->*Field;
    return 0;
}

int32 CDECL CharacterMaxWalkSpeed(uint64 Key, uint8 Write, float* Value)
{
    return MovementSpeed(Key, Write, Value, &UCharacterMovementComponent::MaxWalkSpeed);
}

int32 CDECL CharacterJumpZVelocity(uint64 Key, uint8 Write, float* Value)
{
    return MovementSpeed(Key, Write, Value, &UCharacterMovementComponent::JumpZVelocity);
}
} // namespace OrbitNative
