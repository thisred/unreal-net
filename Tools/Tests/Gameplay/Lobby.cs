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

    private sealed class DownloadProgress(string id, int gameThread) : IProgress<FeatureDownloadProgress>
    {
        public volatile bool PartialChunk;
        public int Completed;
        public int Total;

        public void Report(FeatureDownloadProgress update)
        {
            if (Environment.CurrentManagedThreadId == gameThread || update.Id != id ||
                update.CompletedFiles < Completed || update.CompletedFiles > update.TotalFiles ||
                update.BytesReceived < 0 || update.BytesReceived > update.TotalBytes)
                throw new InvalidOperationException("Unexpected download progress or thread.");
            Completed = update.CompletedFiles;
            Total = update.TotalFiles;
            if (update.FileName.EndsWith(".ucas", StringComparison.Ordinal) &&
                update.BytesReceived > 0 && update.BytesReceived < update.TotalBytes)
                PartialChunk = true;
        }
    }

    private static async Task Download(ActorWorld world, string id, bool pause, Action<string> log)
    {
        int gameThread = Environment.CurrentManagedThreadId;
        var progress = new DownloadProgress(id, gameThread);
        using var stop = new CancellationTokenSource();
        var origin = new Uri(Environment.GetEnvironmentVariable("UNREALNET_FEATURE_URL")!);
        ulong frame = world.FrameNumber;
        var job = world.DownloadFeatureAsync(id, origin, progress, stop.Token);
        if (pause)
        {
            // The HTTP fixture holds back the rest of the chunk while the lobby keeps ticking.
            do { await world.NextFrameAsync(); } while (!progress.PartialChunk && !job.IsCompleted);
            if (progress.PartialChunk && !job.IsCompleted && world.FrameNumber > frame)
            {
                log($"background {id}");
                stop.Cancel();
            }
        }
        string outcome;
        try
        {
            await job.ConfigureAwait(false);
            if (progress.Completed == 0 || progress.Completed != progress.Total)
                throw new InvalidOperationException("Missing final progress.");
            outcome = $"installed {id} files={progress.Total}";
        }
        catch (OperationCanceledException) when (stop.IsCancellationRequested) { outcome = $"paused {id}"; }
        catch (InvalidDataException) { outcome = $"damaged {id}"; }
        await world.SwitchToGameThreadAsync();
        if (Environment.CurrentManagedThreadId != gameThread || world.MapPackageName != "/Engine/Maps/Entry")
            throw new InvalidOperationException("Download left the lobby or did not resume on the game thread.");
        log(outcome);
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
                if (id.StartsWith("fetch ", StringComparison.Ordinal) || id.StartsWith("pause ", StringComparison.Ordinal))
                {
                    await Download(world, id[6..], id[0] == 'p', Log);
                    continue;
                }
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
