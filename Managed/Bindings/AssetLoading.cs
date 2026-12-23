using System.Threading.Tasks.Sources;

namespace Orbit.Bindings;

public sealed partial class ActorWorld
{
    private List<AssetRequest> _loads = [];
    private List<AssetRequest>? _previousLoads;
    private bool _closingLoads;

    internal bool HasPendingAssets
    {
        get { return _loads.Count != 0; }
    }

    /// <summary>Await once on the game thread. A successful load resumes at world tick end, even on a cache hit.
    /// Assign the borrowed asset to a UE owner before yielding again. Reload and world teardown cancel pending loads.</summary>
    public ValueTask<T> LoadAsync<T>(string path, CancellationToken cancellationToken = default) where T : UObject
    {
        if (_closingLoads || !IsConnected)
        {
            throw new ObjectDisposedException(nameof(ActorWorld), "The current module is retiring.");
        }
        if (cancellationToken.IsCancellationRequested)
        {
            return ValueTask.FromCanceled<T>(cancellationToken);
        }
        ulong id = StartAssetLoad<T>(path, BeginLoadAssetSlot);
        var request = new AssetRequest<T>(id, path, cancellationToken);
        _loads.Add(request);
        return request.AsValueTask();
    }

    internal void BeginAssetReload()
    {
        if (_previousLoads != null || _closingLoads)
        {
            throw new InvalidOperationException("An asset scope is already changing.");
        }
        _previousLoads = _loads;
        _loads = [];
    }

    internal void EndAssetReload(bool commit)
    {
        var previous = _previousLoads ?? throw new InvalidOperationException("No candidate asset scope.");
        _previousLoads = null;
        var retired = commit ? previous : _loads;
        if (!commit)
        {
            _loads = previous;
        }
        // Do not allow cancellation handlers to enqueue loads into the surviving module.
        _closingLoads = true;
        try
        {
            Drain(retired);
        }
        finally
        {
            _closingLoads = false;
        }
    }

    internal void CancelAssetLoads()
    {
        _closingLoads = true;
        Drain(_loads);
        if (_previousLoads != null)
        {
            Drain(_previousLoads);
            _previousLoads = null;
        }
    }

    private void Drain(List<AssetRequest> requests)
    {
        foreach (var request in requests)
        {
            try
            {
                request.Cancel();
            }
            finally
            {
                ReleaseAsset(request.Id);
            }
        }
        requests.Clear();
    }

    internal unsafe void PumpAssetLoads()
    {
        var poll = (delegate* unmanaged[Cdecl]<ulong, ulong*, int>)Function(PollLoadAssetSlot);
        // A continuation can enqueue another load. Only process requests present at tick entry.
        for (int i = _loads.Count - 1; i >= 0; --i)
        {
            var request = _loads[i];
            ulong key = 0;
            int result = request.Token.IsCancellationRequested ? 0 : poll(request.Id, &key);
            if (result == 1)
            {
                continue;
            }
            _loads[i] = _loads[^1];
            _loads.RemoveAt(_loads.Count - 1);
            try
            {
                if (request.Token.IsCancellationRequested)
                {
                    request.Cancel();
                }
                else
                {
                    request.Complete(this, result, key);
                }
            }
            finally
            {
                ReleaseAsset(request.Id);
            }
        }
    }

    private unsafe void ReleaseAsset(ulong id)
    {
        var release = (delegate* unmanaged[Cdecl]<ulong, int>)Function(ReleaseLoadAssetSlot);
        AActor.Check(release(id));
    }

    private abstract class AssetRequest(ulong id, CancellationToken token)
    {
        internal ulong Id { get; } = id;
        internal CancellationToken Token { get; } = token;
        internal abstract void Complete(ActorWorld world, int result, ulong key);
        internal abstract void Cancel();
    }

    private sealed class AssetRequest<T>(ulong id, string path, CancellationToken token)
        : AssetRequest(id, token), IValueTaskSource<T> where T : UObject
    {
        private ManualResetValueTaskSourceCore<T> _source;

        internal ValueTask<T> AsValueTask()
        {
            return new ValueTask<T>(this, _source.Version);
        }

        internal override void Cancel()
        {
            _source.SetException(new OperationCanceledException(Token.IsCancellationRequested ? Token : new CancellationToken(true)));
        }

        internal override void Complete(ActorWorld world, int result, ulong key)
        {
            T asset;
            try
            {
                if (result == -4)
                {
                    throw new TypeLoadException($"Could not load {typeof(T).Name} at '{path}'. Check the asset type and cooked assets.");
                }
                AActor.Check(result);
                asset = world.GetObjectProxy<T>(key) ?? throw new InvalidOperationException("UE returned no asset.");
            }
            catch (Exception ex)
            {
                _source.SetException(ex);
                return;
            }
            _source.SetResult(asset);
        }

        public T GetResult(short token)
        {
            return _source.GetResult(token);
        }

        public ValueTaskSourceStatus GetStatus(short token)
        {
            return _source.GetStatus(token);
        }

        public void OnCompleted(Action<object?> continuation, object? state, short token, ValueTaskSourceOnCompletedFlags flags)
        {
            // UE owns the game thread. Never post a direct await to a foreign SynchronizationContext.
            _source.OnCompleted(continuation, state, token, flags & ~ValueTaskSourceOnCompletedFlags.UseSchedulingContext);
        }
    }
}
