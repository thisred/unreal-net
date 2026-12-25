using System.Threading.Tasks.Sources;

namespace Orbit.Bindings;

public sealed partial class ActorWorld
{
    /// <summary>Query the UE Asset Manager without loading the object. Returns null for unknown or pathless IDs.</summary>
    public unsafe string? GetPrimaryAssetPath(FPrimaryAssetId id)
    {
        if (!id.IsValid) return null;
        const int capacity = 4096;
        char* text = stackalloc char[capacity];
        var query = (delegate* unmanaged[Cdecl]<uint, char*, int, char*, int, char*, int, int>)Function(PrimaryAssetPathSlot);
        string type = id.PrimaryAssetType.Name.WireName, name = id.PrimaryAssetName.WireName;
        fixed (char* t = type, n = name)
        {
            int length = query(_mount, t, type.Length, n, name.Length, text, capacity);
            if (length < 0) AActor.Check(length);
            return length == 0 ? null : new string(text, 0, length);
        }
    }

    /// <summary>Request local, non-spatialized playback of a loaded sound. Start time is in seconds.
    /// The optional owner participates in sound concurrency. UE skips playback when audio is disabled.</summary>
    public unsafe void PlaySound2D(USoundBase sound, float volume = 1f, float pitch = 1f,
        float startTime = 0f, bool isUiSound = true, AActor? owner = null)
    {
        ArgumentNullException.ThrowIfNull(sound);
        if (!float.IsFinite(volume) || volume < 0) throw new ArgumentOutOfRangeException(nameof(volume));
        if (!float.IsFinite(pitch) || pitch <= 0) throw new ArgumentOutOfRangeException(nameof(pitch));
        if (!float.IsFinite(startTime) || startTime < 0) throw new ArgumentOutOfRangeException(nameof(startTime));
        if (owner != null && !ReferenceEquals(owner.World, this))
            throw new ArgumentException("The actor belongs to a different world.", nameof(owner));
        ulong key = sound.GetNativeKey(this);
        var play = (delegate* unmanaged[Cdecl]<uint, ulong, float, float, float, byte, ulong, int>)Function(PlaySound2DSlot);
        int result = play(_mount, key, volume, pitch, startTime, isUiSound ? (byte)1 : (byte)0, owner?.Id.Key ?? 0);
        if (result == -1) throw new ObjectDisposedException(nameof(sound), "The sound, owner or world is no longer valid.");
        AActor.Check(result);
    }

    internal bool HasPendingAssets
    {
        get { return _schedule.Assets.Count != 0; }
    }

    /// <summary>Await once on the game thread. A successful load resumes at world tick end, even on a cache hit.
    /// Assign the borrowed asset to a UE owner before yielding again. Reload and world teardown cancel pending loads.</summary>
    public ValueTask<T> LoadAsync<T>(string path, CancellationToken cancellationToken = default) where T : UObject
        => ScheduleAsset<T>(path, false, cancellationToken);

    /// <summary>Await the same preload node used by Blueprint. Retain the result on a UE owner across GC.</summary>
    public ValueTask<T> LoadPrimaryAssetAsync<T>(FPrimaryAssetId id, CancellationToken cancellationToken = default) where T : UObject
    {
        if (cancellationToken.IsCancellationRequested) return ValueTask.FromCanceled<T>(cancellationToken);
        string path = GetPrimaryAssetPath(id) ?? throw new FileNotFoundException($"Unknown primary asset {id}.");
        return ScheduleAsset<T>(path, true, cancellationToken);
    }

    private ValueTask<T> ScheduleAsset<T>(string path, bool primary, CancellationToken cancellationToken) where T : UObject
    {
        ObjectDisposedException.ThrowIf(!IsConnected, this);
        var owner = CurrentInvocation();
        if (owner.Canceled(cancellationToken) is { } canceled)
        {
            return ValueTask.FromCanceled<T>(canceled);
        }
        ulong id = StartAssetLoad<T>(path, primary ? BeginPrimaryAssetSlot : BeginLoadAssetSlot, primary);
        var request = new AssetRequest<T>(id, path, owner, cancellationToken);
        owner.Schedule.Assets.Add(request);
        return request.AsValueTask();
    }

    private void CancelAssetLoads(List<AssetRequest> requests)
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
        var loads = _schedule.Assets;
        if (loads.Count == 0) return;
        var poll = (delegate* unmanaged[Cdecl]<ulong, ulong*, int>)Function(PollLoadAssetSlot);
        // A continuation can enqueue another load. Only process requests present at tick entry.
        for (int i = loads.Count - 1; i >= 0; --i)
        {
            var request = loads[i];
            ulong key = 0;
            int result = request.Canceled.HasValue ? 0 : poll(request.Id, &key);
            if (result == 1)
            {
                continue;
            }
            loads[i] = loads[^1];
            loads.RemoveAt(loads.Count - 1);
            try
            {
                if (request.Canceled.HasValue)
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

    private abstract class AssetRequest(ulong id, Invocation owner, CancellationToken token)
    {
        internal ulong Id { get; } = id;
        internal CancellationToken? Canceled
        {
            get { return owner.Canceled(token); }
        }
        internal abstract void Complete(ActorWorld world, int result, ulong key);
        internal abstract void Cancel();
    }

    private sealed class AssetRequest<T>(ulong id, string path, Invocation owner, CancellationToken token)
        : AssetRequest(id, owner, token), IValueTaskSource<T> where T : UObject
    {
        private ManualResetValueTaskSourceCore<T> _source;

        internal ValueTask<T> AsValueTask()
        {
            return new ValueTask<T>(this, _source.Version);
        }

        internal override void Cancel()
        {
            _source.SetException(new OperationCanceledException(Canceled ?? new CancellationToken(true)));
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
