namespace Orbit.Game;

internal static class ScanRules
{
    internal const int Version = 1;
    internal const int Gain = 12;
    internal const uint Color = 0x63EDDA;
    internal const string Sector = "SECTOR  01   /   CYGNUS";
    internal const string Title = "Deep space scan";

    internal static int Advance(int signal)
    {
        return Math.Min(signal + Gain, 100);
    }
}
