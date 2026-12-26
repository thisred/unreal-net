using Orbit.Bindings;
using Orbit.Contracts;

namespace ReloadProbe;

// Built four times with the same assembly identity. Only proxy declarations
// differ between the compatible V2 and its two incompatible variants.
[BlueprintProxy("/Game/Probe/BP_Worker.BP_Worker_C")]
public sealed class WorkerView(AActor target) : BlueprintProxy(target, "/Game/Probe/BP_Worker.BP_Worker_C")
{
#if PROPERTY
    [BlueprintMember("NewCount")]
#else
    [BlueprintMember("Count")]
#endif
    public int Count => 0;

    [BlueprintMember("Deliver")]
#if FUNCTION
    public bool Deliver(ref int amount) => true;
#else
    public bool Deliver(int amount) => true;
#endif
}

[UClass]
public sealed class UProbeSubsystem : UWorldSubsystem
{
    public override void OnWorldStart()
    {
        AppContext.SetData("Probe.Starts", (AppContext.GetData("Probe.Starts") as int? ?? 0) + 1);
        if (AppContext.GetData("Probe.Reject") is true)
            throw new InvalidDataException("A rejected subsystem was started.");
    }

    public override void OnWorldStop() =>
        AppContext.SetData("Probe.Stops", (AppContext.GetData("Probe.Stops") as int? ?? 0) + 1);
}

[UClass]
public sealed class AProbe : AActor
{
    public override void OnReload()
    {
        if (!IsValid()) throw new InvalidDataException("The owner's read-only query failed.");
        ActorWorld world = World;
        Entry.AssertReadOnly(world);
        LifetimeToken.Register(() =>
        {
            if (AppContext.GetData("Probe.Reject") is not true) return;
            Entry.AssertReadOnly(world);
            AppContext.SetData("Probe.Revoked", true);
        });
    }

    public override void OnReloadCommitted()
    {
        World.SpawnTargetPoint(default);
        AppContext.SetData("Probe.Activated", true);
    }
}

public sealed class Entry : IGameEntry
{
#if BASELINE
    public int Version => 1;
#else
    public int Version => 2;
#endif
    public ulong BindingSchema => ActorWorld.Schema;
    public Entry() => AppContext.SetData("Probe.Created", Version);
    public void StartWorld(ActorWorld world) { }

    internal static void AssertReadOnly(ActorWorld world)
    {
        try { world.SpawnTargetPoint(default); }
        catch (InvalidOperationException e) when (e.Message.Contains("read-only reload")) { return; }
        throw new InvalidDataException("A candidate changed the game world before commit.");
    }

    public void OnWorldReload(ActorWorld world)
    {
        if (world.GetSubsystem<UProbeSubsystem>() == null || AppContext.GetData("Probe.Starts") is not 1)
            throw new InvalidDataException("Cannot resolve an inactive subsystem during validation.");
        AssertReadOnly(world);
        if (AppContext.GetData("Probe.Reject") is true)
        {
            AppContext.SetData("Probe.Context", ExecutionContext.Capture());
            _ = CancelAsync(world);
            throw new ApplicationException("candidate rejected");
        }
    }

    private static async Task CancelAsync(ActorWorld world)
    {
        try { await world.NextFrameAsync(); }
        catch (OperationCanceledException)
        {
            AssertReadOnly(world);
            AppContext.SetData("Probe.Canceled", true);
        }
    }

    public void OnWorldReloadCommitted(ActorWorld world)
    {
        AppContext.SetData("Probe.Committed", true);
        throw new ApplicationException("expected post-commit error");
    }
}
