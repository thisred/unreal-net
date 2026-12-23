using Orbit.Bindings;

namespace Orbit.Contracts;

public struct ScanScriptState
{
    public ComponentId Volume;
    public ComponentId Camera;
    public int Ticks;
    public double Seconds;
    public int Charge;
    public int Reloads;
    public bool Playing;
}
