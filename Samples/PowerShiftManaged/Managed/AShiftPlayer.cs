using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass(DefaultPawn = true)]
[CharacterDefaults(CapsuleRadius = 40, CapsuleHalfHeight = 90, BaseEyeHeight = 70,
    UseControllerRotationYaw = true, UseControllerRotationPitch = false, UseControllerRotationRoll = false,
    MaxWalkSpeed = 400, MaxAcceleration = 3000, BrakingDecelerationWalking = 3000,
    MaxStepHeight = 15, CanJump = false, CanCrouch = false, OrientRotationToMovement = false)]
public sealed partial class AShiftPlayer : ACharacter
{
    [DefaultComponent]
    [CameraDefaults(Z = 70, UsePawnControlRotation = true, FieldOfView = 90,
        ManualExposure = true, ApplyPhysicalCameraExposure = false, ExposureBias = 0,
        MotionBlurAmount = 0, BloomIntensity = .25f)]
    public UCameraComponent Camera { get; private set; } = null!;

    internal void ResetView(FVector feet)
    {
        var movement = GetCharacterMovement();
        movement.ConsumeInputVector();
        movement.StopMovementImmediately();
        var center = feet + new FVector(0, 0, GetCapsuleComponent().GetScaledCapsuleHalfHeight());
        SetActorLocationAndRotation(center, default, teleport: true);
        if (GetController() is APlayerController controller) controller.SetControlRotation(default);
        Camera.SetRelativeRotation(default);
    }
}

[UClass(DefaultPlayerController = true)]
public sealed partial class AShiftController : APlayerController
{
    private bool _ready;

    // The local input component may be created after BeginPlay. This also reinstalls mappings on reload.
    public override void Tick(float deltaSeconds)
    {
        if (_ready || !IsLocalController() || GetPawn() == null || World.GetPlayerController()?.Id != Id) return;
        World.AddRuntimeInputMapping("IA_Move", EInputActionValueType.Axis2D,
            [new("D"), new("A", Negate: true), new("W", Swizzle: true), new("S", Negate: true, Swizzle: true)],
            InputForward.Move, cumulative: true);
        World.AddRuntimeInputMapping("IA_Look", EInputActionValueType.Axis2D, [new("Mouse2D")],
            InputForward.Look, scale: 1.4f);
        World.AddRuntimeInputMapping("IA_Quit", EInputActionValueType.Boolean, [new("Escape")], InputForward.Quit);
        SetInputModeGameOnly();
        _ready = true;
    }
}
