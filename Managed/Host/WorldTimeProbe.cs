using Orbit.Bindings;

namespace Orbit.Host;

internal static class WorldTimeProbe
{
    internal static TaskCompletionSource StartLateWorker(ActorWorld world, string directory, int attempt)
    {
        var gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        _ = ResumeAfterReloadAsync(gate.Task, world, directory, attempt);
        return gate;
    }

    private static async Task ResumeAfterReloadAsync(Task gate, ActorWorld world, string directory, int attempt)
    {
        int origin = Environment.CurrentManagedThreadId;
        await gate.ConfigureAwait(false);
        int worker = Environment.CurrentManagedThreadId;
        string result;
        try
        {
            await world.SwitchToGameThreadAsync();
            result = world.FrameNumber > 0 ? "Resumed" : "NoFrame";
        }
        catch (OperationCanceledException)
        {
            result = "Canceled";
        }
        catch (Exception ex)
        {
            result = ex.GetType().Name;
        }
        File.WriteAllText(Path.Combine(directory, $"worker-{attempt}.txt"),
            $"{origin},{worker},{Environment.CurrentManagedThreadId},{result}");
    }

    internal static void Begin(string evidence, AActor actor)
    {
        _ = ObserveLifetimeAsync(evidence, actor, "BeginPlay", 1);
    }

    internal static void Track(string evidence, AActor actor, int version)
    {
        _ = ObserveLifetimeAsync(evidence, actor, "Reload", version);
        _ = ObserveClockAsync(evidence, actor, version);
    }

    private static async Task ObserveClockAsync(string evidence, AActor actor, int version)
    {
        var world = actor.World;
        int thread = Environment.CurrentManagedThreadId;
        int worker = 0, resumed = 0;
        bool guarded = false;
        ulong start = 0, switched = 0, first = 0, second = 0;
        double before = 0, after = 0;
        string outcome;
        try
        {
            start = world.FrameNumber;
            // A small Task.Run can finish before await suspends, leaving the test on the UE thread.
            await Task.CompletedTask.ConfigureAwait(ConfigureAwaitOptions.ForceYielding);
            worker = Environment.CurrentManagedThreadId;
            try
            {
                _ = world.FrameNumber;
            }
            catch (InvalidOperationException)
            {
                guarded = true;
            }
            await world.SwitchToGameThreadAsync();
            resumed = Environment.CurrentManagedThreadId;
            switched = world.FrameNumber;
            await world.NextFrameAsync();
            first = world.FrameNumber;
            await world.NextFrameAsync();
            second = world.FrameNumber;
            before = world.GameTimeSeconds;
            await world.DelayAsync(0.01);
            after = world.GameTimeSeconds;
            outcome = actor.IsValid() && !actor.LifetimeToken.IsCancellationRequested ? "Completed" : "Expired";
        }
        catch (Exception ex)
        {
            outcome = ex.GetType().Name;
        }
        Write(evidence, "world-time.csv",
            "Actor,Version,Thread,Worker,Guarded,Resumed,Start,Switched,First,Second,Before,After,Outcome",
            FormattableString.Invariant($"{actor.Id.Key},{version},{thread},{worker},{guarded},{resumed},{start},{switched},{first},{second},{before:R},{after:R},{outcome}"));
    }

    private static async Task ObserveLifetimeAsync(string evidence, AActor actor, string phase, int version)
    {
        var world = actor.World;
        var lifetime = actor.LifetimeToken;
        string outcome;
        ulong frame = 0;
        try
        {
            // Deliberately omit the token. The owning behavior must cancel this wait automatically.
            await world.DelayAsync(3600);
            outcome = "Elapsed";
        }
        catch (OperationCanceledException)
        {
            outcome = "Canceled";
            try
            {
                frame = world.FrameNumber;
            }
            catch (InvalidOperationException)
            {
                // The clock can already be unavailable during world teardown.
            }
        }
        catch (Exception ex)
        {
            outcome = ex.GetType().Name;
        }
        Write(evidence, "world-cancellations.csv", "Actor,Phase,Version,Thread,Frame,LifetimeCanceled,Outcome",
            $"{actor.Id.Key},{phase},{version},{Environment.CurrentManagedThreadId},{frame},{lifetime.IsCancellationRequested},{outcome}");
    }

    private static void Write(string evidence, string file, string header, string row)
    {
        string path = Path.Combine(evidence, file);
        if (!File.Exists(path))
        {
            File.WriteAllText(path, header + "\n");
        }
        File.AppendAllText(path, row + "\n");
    }
}
