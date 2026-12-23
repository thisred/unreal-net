using Orbit.Bindings;

namespace Orbit.Contracts;

public interface IGameEntry
{
    int Version { get; }
    ulong BindingSchema { get; }

    /// <summary>Called once for a UE world, before its Actors begin play. A DLL replacement restores existing Actors.</summary>
    void StartWorld(ActorWorld world);
    IScanScreen CreateScreen(OrbitPanel view, ScanState state);
}
