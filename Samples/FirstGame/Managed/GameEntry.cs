using Orbit.Bindings;
using Orbit.Contracts;

namespace FirstGame;

public sealed class GameEntry : IGameEntry
{
#if GAME_PATCH
    internal const int Revision = 2;
#else
    internal const int Revision = 1;
#endif

    public int Version { get; } = Revision;
    public ulong BindingSchema { get; } = ActorWorld.Schema;

    public void StartWorld(ActorWorld world)
    {
        world.SpawnActor<AFirstGameBeacon>(new FVector(100, 200, 300));
    }
}
