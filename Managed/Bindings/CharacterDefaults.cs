namespace Orbit.Bindings;

/// <summary>
/// Set native constructor defaults for a [UClass] ACharacter. Omitted settings keep the UE defaults.
/// Distances are centimetres, speeds are centimetres per second. Rebuild the editor after changes.
/// </summary>
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class CharacterDefaultsAttribute : Attribute
{
    public float CapsuleRadius { get; set; }
    public float CapsuleHalfHeight { get; set; }
    public float BaseEyeHeight { get; set; }
    public bool UseControllerRotationYaw { get; set; }
    public bool UseControllerRotationPitch { get; set; }
    public bool UseControllerRotationRoll { get; set; }
    public float MaxWalkSpeed { get; set; }
    public float MaxAcceleration { get; set; }
    public float BrakingDecelerationWalking { get; set; }
    public float MaxStepHeight { get; set; }
    public bool CanJump { get; set; }
    public bool CanCrouch { get; set; }
    public bool OrientRotationToMovement { get; set; }
}

/// <summary>
/// Set native defaults on a [DefaultComponent] UCameraComponent. Position is relative to its parent
/// in centimetres. Only explicitly supplied settings override the camera's built-in defaults.
/// </summary>
[AttributeUsage(AttributeTargets.Property, Inherited = false)]
public sealed class CameraDefaultsAttribute : Attribute
{
    public float X { get; set; }
    public float Y { get; set; }
    public float Z { get; set; }
    public bool UsePawnControlRotation { get; set; }
    public float FieldOfView { get; set; }
    /// <summary>True selects manual exposure. False leaves the exposure mode to the scene.</summary>
    public bool ManualExposure { get; set; }
    public bool ApplyPhysicalCameraExposure { get; set; }
    public float ExposureBias { get; set; }
    public float MotionBlurAmount { get; set; }
    public float BloomIntensity { get; set; }
}
