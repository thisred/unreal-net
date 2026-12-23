namespace Orbit.Game;

internal static class ScanRules
{
    internal const int Version = 1;
    internal const int DamageMultiplier = 1;
    internal const int ChargeMultiplier = 1;
    internal const int Gain = 12;
    internal const uint Color = 0x63EDDA;
    internal const string Sector = "SECTOR  01   /   CYGNUS";
    internal const string Title = "Deep space scan";
    internal const string TargetClass = "/Game/Orbit/Blueprints/BP_ScanTarget.BP_ScanTarget_C";
    internal const double MeshHeight = 0;
    internal const double MeshScale = 1;
    internal const string MeshPath = "/Engine/BasicShapes/Sphere";
    internal const float FieldOfView = 75;
    internal static readonly Orbit.Bindings.FVector ScanExtent = new(6, 6, 5);

    internal static int Advance(int signal)
    {
        return Math.Min(signal + Gain, 100);
    }
}
