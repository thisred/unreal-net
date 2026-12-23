using Orbit.Bindings;

namespace Orbit.Contracts;

public partial interface IGameEntry
{
    int Version { get; }
    ulong BindingSchema { get; }

    /// <summary>Called once for a UE world, before its Actors begin play. A DLL replacement restores existing Actors.</summary>
    void StartWorld(ActorWorld world);

    /// <summary>Runs on the candidate after script restoration, before retiring the old module.
    /// Throwing rejects the candidate. Direct changes to UE objects are not rolled back.</summary>
    void OnWorldReload(ActorWorld world)
    {
    }
}
