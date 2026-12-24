using System.Runtime.InteropServices;

namespace Orbit.Bindings;

/// <summary>Eight bits per channel in logical RGBA order.</summary>
public readonly record struct FColor(byte R, byte G, byte B, byte A = 255);

[StructLayout(LayoutKind.Sequential)]
public readonly record struct FLinearColor(float R, float G, float B, float A = 1)
{
    /// <summary>Clamp and round to bytes, optionally encoding RGB as sRGB. Alpha stays linear.</summary>
    public FColor ToFColor(bool sRGB)
    {
        Validate();
        return new FColor(Channel(R, sRGB), Channel(G, sRGB), Channel(B, sRGB), Channel(A, false));

        static byte Channel(float value, bool encode)
        {
            value = Math.Clamp(value, 0f, 1f);
            if (encode)
                value = value <= 0.0031308f ? 12.92f * value : 1.055f * MathF.Pow(value, 1f / 2.4f) - 0.055f;
            return (byte)(value * 255f + 0.5f);
        }
    }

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
