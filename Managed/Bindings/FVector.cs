using System.Runtime.InteropServices;

namespace Orbit.Bindings;

[StructLayout(LayoutKind.Sequential)]
public readonly record struct FVector(double X, double Y, double Z)
{
    internal void Validate()
    {
        if (!double.IsFinite(X) || !double.IsFinite(Y) || !double.IsFinite(Z))
        {
            throw new ArgumentOutOfRangeException(nameof(FVector), "Expected finite coordinates.");
        }
    }
}
