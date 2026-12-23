using System.Collections.Concurrent;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed class AsyncAssetProbe(string evidence, ActorWorld world)
{
    private const string Mesh = "/Engine/BasicShapes/Cylinder";
    private const string Texture = "/Game/Orbit/Signals/T_SignalB.T_SignalB";
    private readonly ConcurrentQueue<string> _results = new();
    private int _attempt;

    internal static async Task ObserveMonsterAsync(string directory, AActor actor, int version)
    {
        int thread = Environment.CurrentManagedThreadId;
        string outcome;
        try
        {
            var model = await actor.World.LoadAsync<UStaticMesh>(Mesh);
            string name = model.GetName();
            var pattern = await actor.World.LoadAsync<UTexture2D>(Texture);
            outcome = actor.IsValid() && thread == Environment.CurrentManagedThreadId
                ? $"{name},{pattern.GetName()}"
                : "Expired,";
        }
        catch (Exception ex)
        {
            outcome = $"{ex.GetType().Name},";
        }
        File.AppendAllText(Path.Combine(directory, "monster-assets.csv"), $"{actor.Id.Key},{version},{outcome}\n");
    }

    internal void Start()
    {
        _ = ObserveAsync<UStaticMesh>("Mesh", Mesh);
        _ = ObserveAsync<UTexture2D>("Texture", Texture);
        _ = ObserveAsync<UMaterialInterface>("Material", "/Game/Orbit/Signals/M_SignalPreview");
        _ = ObserveAsync<UTexture2D>("WrongType", Mesh);
        _ = ObserveAsync<UStaticMesh>("Missing", "/Game/Orbit/Signals/MissingMesh");
        _ = ObserveAsync<UStaticMesh>("Malformed", "Cylinder");
        _ = ObserveAsync<ULevel>("Unsupported", Mesh);
        _ = ObserveAsync<UStaticMesh>("PreCanceled", Mesh, token: new CancellationToken(canceled: true));
        _ = CancelPendingAsync();
    }

    private async Task CancelPendingAsync()
    {
        using var source = new CancellationTokenSource();
        var pending = ObserveAsync<UStaticMesh>("Explicit", Mesh, token: source.Token);
        source.Cancel();
        await pending;
    }

    internal void BeforeReload(IGameEntry game)
    {
        _ = ObserveAsync<UTexture2D>("Current", Texture, ++_attempt, game);
    }

    internal void Candidate(IGameEntry game)
    {
        _ = ObserveAsync<UTexture2D>("Candidate", Texture, _attempt, game);
    }

    internal void BeforeStop()
    {
        _ = ObserveAsync<UStaticMesh>("Teardown", Mesh);
    }

    internal void Stopped(int remaining)
    {
        _results.Enqueue($"Stopped,0,0,{remaining},False,{Environment.CurrentManagedThreadId}");
        File.WriteAllLines(Path.Combine(evidence, "async-assets.csv"),
            ["Phase,Attempt,Version,Outcome,Deferred,Thread", .. _results]);
    }

    private async Task ObserveAsync<T>(string phase, string path, int attempt = 0, IGameEntry? game = null,
        CancellationToken token = default) where T : UObject
    {
        bool deferred = false;
        string outcome;
        try
        {
            var request = world.LoadAsync<T>(path, token);
            deferred = !request.IsCompleted;
            var asset = await request;
            outcome = ReferenceEquals(asset, world.Load<T>(path)) ? asset.GetName() : "ProxyChanged";
        }
        catch (OperationCanceledException ex)
        {
            outcome = !token.CanBeCanceled || (token.IsCancellationRequested && ex.CancellationToken == token)
                ? "Canceled"
                : "TokenMismatch";
        }
        catch (Exception ex)
        {
            outcome = ex.GetType().Name;
        }
        // Keep the collectible entry alive until the continuation actually runs, including on rollback.
        int version = game?.Version ?? 0;
        _results.Enqueue($"{phase},{attempt},{version},{outcome},{deferred},{Environment.CurrentManagedThreadId}");
    }
}
