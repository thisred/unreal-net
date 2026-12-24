#include "ShiftPlayer.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/LocalPlayer.h"
#include "Engine/Scene.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Engine/World.h"

AShiftPlayer::AShiftPlayer()
{
    GetCapsuleComponent()->InitCapsuleSize(40.f, 90.f);
    BaseEyeHeight = 70.f;
    bUseControllerRotationYaw = true;
    bUseControllerRotationPitch = false;
    bUseControllerRotationRoll = false;

    UCharacterMovementComponent *Walking = GetCharacterMovement();
    Walking->MaxWalkSpeed = 400.f;
    Walking->MaxAcceleration = 3000.f;
    Walking->BrakingDecelerationWalking = 3000.f;
    Walking->MaxStepHeight = 15.f;
    Walking->GetNavAgentPropertiesRef().bCanJump = false;
    Walking->GetNavAgentPropertiesRef().bCanCrouch = false;
    Walking->bOrientRotationToMovement = false;

    Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
    Camera->SetupAttachment(GetCapsuleComponent());
    Camera->SetRelativeLocation(FVector(0, 0, BaseEyeHeight));
    Camera->bUsePawnControlRotation = true;
    Camera->SetFieldOfView(90.f);
    FPostProcessSettings &Post = Camera->PostProcessSettings;
    Post.bOverride_AutoExposureMethod = true;
    Post.AutoExposureMethod = AEM_Manual;
    Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
    Post.AutoExposureApplyPhysicalCameraExposure = false;
    Post.bOverride_AutoExposureBias = true;
    Post.AutoExposureBias = 0.f;
    Post.bOverride_MotionBlurAmount = true;
    Post.MotionBlurAmount = 0.f;
    Post.bOverride_BloomIntensity = true;
    Post.BloomIntensity = .25f;
}

void AShiftPlayer::SetupPlayerInputComponent(UInputComponent *PlayerInputComponent)
{
    Super::SetupPlayerInputComponent(PlayerInputComponent);
    APlayerController *PC = Cast<APlayerController>(GetController());
    UEnhancedInputComponent *Input = Cast<UEnhancedInputComponent>(PlayerInputComponent);
    if (!PC || !ensure(Input))
    {
        return;
    }
    UEnhancedInputLocalPlayerSubsystem *Subsystem =
        ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer());
    if (!Subsystem)
    {
        return;
    }
    PC->SetShowMouseCursor(false);
    PC->SetInputMode(FInputModeGameOnly());
    Controls = NewObject<UInputMappingContext>(this);
    UInputAction *Walk = NewObject<UInputAction>(Controls, TEXT("IA_Move"));
    Walk->ValueType = EInputActionValueType::Axis2D;
    Walk->AccumulationBehavior = EInputActionAccumulationBehavior::Cumulative;
    // Each keyboard key supplies +X. Swizzle forward/back to Y and negate S/A.
    Controls->MapKey(Walk, EKeys::D);
    Controls->MapKey(Walk, EKeys::A).Modifiers.Add(NewObject<UInputModifierNegate>(Controls));
    Controls->MapKey(Walk, EKeys::W).Modifiers.Add(NewObject<UInputModifierSwizzleAxis>(Controls));
    FEnhancedActionKeyMapping &Back = Controls->MapKey(Walk, EKeys::S);
    Back.Modifiers.Add(NewObject<UInputModifierNegate>(Controls));
    Back.Modifiers.Add(NewObject<UInputModifierSwizzleAxis>(Controls));

    UInputAction *View = NewObject<UInputAction>(Controls, TEXT("IA_Look"));
    View->ValueType = EInputActionValueType::Axis2D;
    Controls->MapKey(View, EKeys::Mouse2D);
    UInputAction *Use = NewObject<UInputAction>(Controls, TEXT("IA_Interact"));
    Controls->MapKey(Use, EKeys::E);
    UInputAction *RestartRoom = NewObject<UInputAction>(Controls, TEXT("IA_ResetRoom"));
    Controls->MapKey(RestartRoom, EKeys::R);

    Input->BindAction(Walk, ETriggerEvent::Triggered, this, &AShiftPlayer::Move);
    Input->BindAction(View, ETriggerEvent::Triggered, this, &AShiftPlayer::Look);
    Input->BindAction(Use, ETriggerEvent::Started, this, &AShiftPlayer::InteractPressed);
    Input->BindAction(RestartRoom, ETriggerEvent::Started, this, &AShiftPlayer::ResetPressed);
    Input->BindAction(RestartRoom, ETriggerEvent::Completed, this, &AShiftPlayer::ResetReleased);
    Input->BindAction(RestartRoom, ETriggerEvent::Canceled, this, &AShiftPlayer::ResetReleased);
    if (GetWorld()->WorldType != EWorldType::PIE)
    {
        UInputAction *Quit = NewObject<UInputAction>(Controls, TEXT("IA_Quit"));
        Controls->MapKey(Quit, EKeys::Escape);
        Input->BindAction(Quit, ETriggerEvent::Started, this, &AShiftPlayer::QuitPlay);
    }
    Subsystem->AddMappingContext(Controls, 0);
}

void AShiftPlayer::QuitPlay()
{
    UKismetSystemLibrary::QuitGame(this, Cast<APlayerController>(GetController()), EQuitPreference::Quit, false);
}

void AShiftPlayer::UnPossessed()
{
    if (const APlayerController *PC = Cast<APlayerController>(GetController()); PC && Controls)
    {
        if (UEnhancedInputLocalPlayerSubsystem *Subsystem =
                ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer()))
        {
            Subsystem->RemoveMappingContext(Controls);
        }
    }
    Controls = nullptr;
    bResetDown = false;
    bPendingInteract = false;
    Super::UnPossessed();
}

void AShiftPlayer::Move(const FInputActionValue &Value)
{
    const FVector2D Axis = Value.Get<FVector2D>();
    AddMovementInput(GetActorForwardVector(), Axis.Y);
    AddMovementInput(GetActorRightVector(), Axis.X);
}

void AShiftPlayer::Look(const FInputActionValue &Value)
{
    const FVector2D Delta = Value.Get<FVector2D>();
    // Mouse2D is already a frame delta, scaled by the mouse sensitivity in BaseInput.ini.
    AddControllerYawInput(Delta.X * 1.4f);
    AddControllerPitchInput(Delta.Y * 1.4f);
}

bool AShiftPlayer::ConsumeInteract()
{
    const bool bPressed = bPendingInteract;
    bPendingInteract = false;
    return bPressed;
}

void AShiftPlayer::ResetView(const FVector &Feet)
{
    bPendingInteract = false;
    bResetDown = false; // Require a fresh press before another reset can start.
    ConsumeMovementInputVector();
    GetCharacterMovement()->StopMovementImmediately();
    const FVector Center = Feet + FVector::UpVector * GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    SetActorLocationAndRotation(Center, FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
    if (AController *PC = GetController())
    {
        PC->SetControlRotation(FRotator::ZeroRotator);
    }
    Camera->SetRelativeRotation(FRotator::ZeroRotator);
}
