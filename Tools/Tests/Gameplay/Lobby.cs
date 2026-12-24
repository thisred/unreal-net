using Orbit.Bindings;
using Orbit.Contracts;

public sealed class Lobby : IGameEntry
{
    public int Version => 1;
    public ulong BindingSchema => ActorWorld.Schema;

    public void StartWorld(ActorWorld world)
    {
        if (world.HasLaunchFlag("FeatureTest")) _ = Poll(world);
    }

    private static async Task Poll(ActorWorld world)
    {
        string dir = Path.Combine(world.GetSavedDirectory(), "FeatureTest");
        Directory.CreateDirectory(dir);
        string request = Path.Combine(dir, "request.txt");
        string trace = Path.Combine(dir, "log.txt");
        void Log(string text) => File.AppendAllText(trace, $"{Environment.ProcessId} {text}\n");
        try
        {
            await world.NextFrameAsync();
            Log($"lobby {world.MapPackageName} pawn={world.GetPlayerController()?.GetPawn()?.GetClassPath()} practice={Journey.PracticeVisits} powershift={Journey.PowerShiftVisits}");
            while (true)
            {
                await world.DelayAsync(.1);
                if (!File.Exists(request)) continue;
                string id = File.ReadAllText(request).Trim();
                File.Delete(request);
                try
                {
                    world.EnterFeature(id);
                    Log($"travel {id}");
                    return;
                }
                catch (Exception ex) { Log($"rejected {id} {ex.Message}"); }
            }
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) { Log($"error {ex}"); }
    }
}
