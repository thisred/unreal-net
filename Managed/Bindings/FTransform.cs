using System.Runtime.InteropServices;

namespace Orbit.Bindings;

[StructLayout(LayoutKind.Sequential)]
public readonly record struct FQuat(double X, double Y, double Z, double W)
{
    public static FQuat Identity { get; } = new(0, 0, 0, 1);

    internal void Validate()
    {
        double lengthSquared = X * X + Y * Y + Z * Z + W * W;
        // Matches TQuat::IsNormalized and UE_THRESH_QUAT_NORMALIZED.
        if (!double.IsFinite(lengthSquared) || Math.Abs(lengthSquared - 1) >= 0.01f)
        {
            throw new ArgumentOutOfRangeException(nameof(FQuat), "Expected a finite, normalized quaternion.");
        }
    }
}

/// <summary>Translation in centimeters, XYZW quaternion and scale. Use Identity for an untransformed object.</summary>
[StructLayout(LayoutKind.Sequential)]
public readonly record struct FTransform(FVector Translation, FQuat Rotation, FVector Scale3D)
{
    public static FTransform Identity { get; } = new(default, FQuat.Identity, new FVector(1, 1, 1));

    internal void Validate()
    {
        Translation.Validate();
        Rotation.Validate();
        Scale3D.Validate();
    }
}
