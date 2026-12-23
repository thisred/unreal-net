namespace Orbit.Game;

internal static class ScanRules
{
    internal const int Version = 2;
    internal const int Gain = 25;
    internal const uint Color = 0xC4A5FF;
    internal const string Sector = "SECTOR  02   /   LYRA";
    internal const string Title = "Pulsar sweep";

    internal static int Advance(int signal)
    {
        return Math.Min(signal + Gain, 100);
    }
}
