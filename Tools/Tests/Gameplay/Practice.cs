using Orbit.Bindings;
using Orbit.Contracts;

public sealed class Practice : IGameEntry
{
    public int Version => 1;
    public ulong BindingSchema => ActorWorld.Schema;

    public void StartWorld(ActorWorld world)
    {
        if (world.HasLaunchFlag("FeatureTest")) _ = Visit(world);
    }

    private static async Task Visit(ActorWorld world)
    {
        await world.DelayAsync(.25);
        File.AppendAllText(Path.Combine(world.GetSavedDirectory(), "FeatureTest", "log.txt"),
            $"{Environment.ProcessId} practice {world.MapPackageName} visit={++Journey.PracticeVisits}\n");
        world.ReturnToLobby();
    }
}
