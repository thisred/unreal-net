using System.Runtime.InteropServices;

namespace Orbit.Host;

internal sealed partial class GameModule
{
    static partial void ResolveDirectory(int version, ref string directory)
    {
        if (version == 2 && RuntimeInformation.RuntimeIdentifier == "iossimulator-arm64"
            && Environment.GetEnvironmentVariable("ORBIT_IOS_PROBE") == "1"
            && Environment.GetEnvironmentVariable("ORBIT_PROBE") is { Length: > 0 } probe)
        {
            directory = probe;
        }
    }
}
