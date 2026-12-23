using System.Runtime.InteropServices;

namespace Orbit.Bindings;

[StructLayout(LayoutKind.Sequential)]
public readonly record struct FLinearColor(float R, float G, float B, float A = 1)
{
    internal void Validate()
    {
        if (!float.IsFinite(R) || !float.IsFinite(G) || !float.IsFinite(B) || !float.IsFinite(A))
        {
            throw new ArgumentOutOfRangeException(nameof(FLinearColor));
        }
    }
}

[StructLayout(LayoutKind.Sequential)]
public readonly record struct FVector2D(double X, double Y)
{
    internal void Validate()
    {
        if (!double.IsFinite(X) || !double.IsFinite(Y))
        {
            throw new ArgumentOutOfRangeException(nameof(FVector2D));
        }
    }
}

[StructLayout(LayoutKind.Sequential)]
public readonly record struct FVector4(double X, double Y, double Z, double W)
{
    internal void Validate()
    {
        if (!double.IsFinite(X) || !double.IsFinite(Y) || !double.IsFinite(Z) || !double.IsFinite(W))
        {
            throw new ArgumentOutOfRangeException(nameof(FVector4));
        }
    }
}
