using System.Runtime.InteropServices;

namespace Orbit.Bindings;

/// <summary>UE rotation in degrees, ordered as pitch, yaw and roll.</summary>
[StructLayout(LayoutKind.Sequential)]
public readonly record struct FRotator(double Pitch, double Yaw, double Roll)
{
    internal void Validate()
    {
        if (!double.IsFinite(Pitch) || !double.IsFinite(Yaw) || !double.IsFinite(Roll))
        {
            throw new ArgumentOutOfRangeException(nameof(FRotator), "Expected finite angles.");
        }
    }
}
