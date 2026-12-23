namespace Orbit.Game;

internal static class ScanRules
{
    internal const int Version = 2;
    internal const int DamageMultiplier = 2;
    internal const int ChargeMultiplier = 2;
    internal const int Gain = 25;
    internal const uint Color = 0xC4A5FF;
    internal const string Sector = "SECTOR  02   /   LYRA";
    internal const string Title = "Pulsar sweep";
    internal const string TargetClass = "/Game/Orbit/Blueprints/BP_ScanRelay.BP_ScanRelay_C";
    internal const double MeshHeight = 40;
    internal const double MeshScale = 1.5;
    internal const string MeshPath = "/Engine/BasicShapes/Cube";
    internal const float FieldOfView = 95;
    internal static readonly Orbit.Bindings.FVector ScanExtent = new(12, 12, 10);

    internal static int Advance(int signal)
    {
        return Math.Min(signal + Gain, 100);
    }
}
