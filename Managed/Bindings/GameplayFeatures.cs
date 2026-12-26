namespace Orbit.Bindings;

/// <summary>Byte counts refer to the current file, including any resumed prefix.</summary>
public readonly record struct FeatureDownloadProgress(
    string Id, string FileName, long BytesReceived, long? TotalBytes, int CompletedFiles, int TotalFiles);

public sealed partial class ActorWorld
{
    // Bound by the standalone host to this world only. The catalog never retains the world.
    internal Action<string?>? TravelToFeature { get; set; }
    internal Func<string, Uri, IProgress<FeatureDownloadProgress>?, CancellationToken, Task>? DownloadGameplayFeature { get; set; }

    /// <summary>
    /// Start on the game thread. The background installer fetches the packaged build's files from
    /// baseUri/BuildId/Id/. Progress and completion may run off-thread. Await SwitchToGameThreadAsync
    /// before calling EnterFeature. Cancellation preserves partial files for a later attempt.
    /// </summary>
    public async Task DownloadFeatureAsync(string id, Uri baseUri, IProgress<FeatureDownloadProgress>? progress = null,
        CancellationToken cancellationToken = default)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(id);
        ArgumentNullException.ThrowIfNull(baseUri);
        if (RejectWorldWrites || Environment.CurrentManagedThreadId != _thread || DownloadGameplayFeature is not { } download)
            throw new InvalidOperationException("Start gameplay downloads in an active feature-enabled game callback.");
        var owner = CurrentInvocation();
        if (owner.Canceled(cancellationToken) is { } canceled) throw new OperationCanceledException(canceled);
        using var combined = CancellationTokenSource.CreateLinkedTokenSource(
            owner.Schedule.DownloadToken, owner.Lifetime, cancellationToken);
        await download(id, baseUri, progress, combined.Token).ConfigureAwait(false);
    }

    /// <summary>Validate a locally installed gameplay package and request travel on the game thread.</summary>
    public void EnterFeature(string id)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(id);
        Travel(id);
    }

    /// <summary>Request travel to the packaged project's default map.</summary>
    public void ReturnToLobby() => Travel(null);

    private void Travel(string? id)
    {
        if (RejectWorldWrites || Environment.CurrentManagedThreadId != _thread || TravelToFeature == null)
            throw new InvalidOperationException("Gameplay travel requires an active feature-enabled world on the game thread.");
        TravelToFeature(id);
    }
}
