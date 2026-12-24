using System.Runtime.InteropServices;

namespace Orbit.Bindings;

[StructLayout(LayoutKind.Sequential)]
public readonly record struct FVector(double X, double Y, double Z)
{
    public static FVector operator +(FVector a, FVector b) => new(a.X + b.X, a.Y + b.Y, a.Z + b.Z);
    public static FVector operator -(FVector a, FVector b) => new(a.X - b.X, a.Y - b.Y, a.Z - b.Z);
    public static FVector operator *(FVector v, double scale) => new(v.X * scale, v.Y * scale, v.Z * scale);
    public static FVector operator *(double scale, FVector v) => v * scale;

    public double Size() => Math.Sqrt(X * X + Y * Y + Z * Z);

    /// <summary>Distance on the XY plane, ignoring height.</summary>
    public static double Dist2D(FVector a, FVector b)
    {
        double dx = a.X - b.X, dy = a.Y - b.Y;
        return Math.Sqrt(dx * dx + dy * dy);
    }

    internal void Validate()
    {
        if (!double.IsFinite(X) || !double.IsFinite(Y) || !double.IsFinite(Z))
        {
            throw new ArgumentOutOfRangeException(nameof(FVector), "Expected finite coordinates.");
        }
    }
}
