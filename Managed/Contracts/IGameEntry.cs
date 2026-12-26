using Orbit.Bindings;

namespace Orbit.Contracts;

public partial interface IGameEntry
{
    int Version { get; }
    ulong BindingSchema { get; }

    /// <summary>Called once for a UE world, before its Actors begin play. A DLL replacement restores existing Actors.</summary>
    void StartWorld(ActorWorld world);

    /// <summary>Runs on the candidate after script restoration, before retiring the old module.
    /// Throw to reject the candidate. World writes are blocked. Avoid external side
    /// effects, including file writes, until OnWorldReloadCommitted.</summary>
    void OnWorldReload(ActorWorld world)
    {
    }

    /// <summary>Runs after the replacement is active. The world is writable and
    /// an exception is reported without attempting to roll back gameplay.</summary>
    void OnWorldReloadCommitted(ActorWorld world)
    {
    }
}
