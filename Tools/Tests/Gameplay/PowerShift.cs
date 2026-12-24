using Orbit.Bindings;
using Orbit.Contracts;

public sealed class PowerShift : IGameEntry
{
    public int Version => 1;
    public ulong BindingSchema => ActorWorld.Schema;

    public void StartWorld(ActorWorld world)
    {
        if (world.HasLaunchFlag("FeatureTest")) _ = CheckVisit(world);
    }

    private static async Task CheckVisit(ActorWorld world)
    {
        await world.DelayAsync(.35);
        int visit = ++Journey.PowerShiftVisits;
        File.AppendAllText(Path.Combine(world.GetSavedDirectory(), "FeatureTest", "log.txt"),
            $"{Environment.ProcessId} powershift {world.MapPackageName} visit={visit} practice={Journey.PracticeVisits}\n");
        if (visit == 1) world.ReturnToLobby();
    }
}
