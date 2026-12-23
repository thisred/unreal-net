using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Game;

public sealed class GameEntry : IGameEntry
{
    public int Version { get; } = ScanRules.Version;
    public ulong BindingSchema { get; } = OrbitPanel.Schema;

    public void StartWorld(ActorWorld world)
    {
        if (!string.IsNullOrEmpty(Environment.GetEnvironmentVariable("ORBIT_MONSTER_PROBE")))
        {
            world.SpawnActor<AMonster>(new FVector(450, 0, 0));
        }
    }

    public IScanScreen CreateScreen(OrbitPanel view, ScanState state)
    {
        return new ScanScreen(view, state);
    }
}
