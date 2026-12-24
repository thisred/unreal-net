using System.Runtime.InteropServices;

namespace Orbit.Bindings;

/// <summary>UE rotation in degrees, ordered as pitch, yaw and roll.</summary>
[StructLayout(LayoutKind.Sequential)]
public readonly record struct FRotator(double Pitch, double Yaw, double Roll)
{
    /// <summary>Unit vector along the rotated local X axis, matching UE's FRotator::Vector().</summary>
    public FVector Vector()
    {
        Validate();
        const double radians = Math.PI / 180;
        var (sinPitch, cosPitch) = Math.SinCos(Pitch % 360 * radians);
        var (sinYaw, cosYaw) = Math.SinCos(Yaw % 360 * radians);
        return new FVector(cosPitch * cosYaw, cosPitch * sinYaw, sinPitch);
    }

    internal void Validate()
    {
        if (!double.IsFinite(Pitch) || !double.IsFinite(Yaw) || !double.IsFinite(Roll))
        {
            throw new ArgumentOutOfRangeException(nameof(FRotator), "Expected finite angles.");
        }
    }
}
