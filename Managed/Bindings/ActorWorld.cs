namespace Orbit.Bindings;

public readonly record struct ActorId
{
    internal ulong Key { get; }

    internal ActorId(ulong key)
    {
        Key = key;
    }
}

public sealed unsafe partial class ActorWorld
{
    private readonly uint _mount;
    private readonly int _thread = Environment.CurrentManagedThreadId;
    private readonly Dictionary<ActorId, WeakReference<AActor>> _proxies = [];
    private nint[] _functions;
    private int _nextSweep = 64;

    internal ActorWorld(uint mount, ReadOnlySpan<nint> functions)
    {
        _mount = mount;
        _functions = functions.ToArray();
    }

    internal void Disconnect()
    {
        _functions = [];
        _proxies.Clear();
    }

    internal nint Function(int slot)
    {
        if (Environment.CurrentManagedThreadId != _thread)
        {
            throw new InvalidOperationException("Access actors on the game thread.");
        }
        ObjectDisposedException.ThrowIf(_functions.Length == 0, this);
        return _functions[slot];
    }

    public AActor SpawnTargetPoint(FVector position)
    {
        position.Validate();
        var spawn = (delegate* unmanaged[Cdecl]<uint, FVector*, ulong*, int>)Function(SpawnTargetPointSlot);
        ulong key;
        if (spawn(_mount, &position, &key) != 0 || key == 0 || key >> 32 != _mount)
        {
            throw new InvalidOperationException("UE could not spawn a target point in this world.");
        }
        return GetProxy(new ActorId(key));
    }

    public AActor? FindActor(ActorId id)
    {
        return IsValid(id) ? GetProxy(id) : null;
    }

    internal bool IsValid(ActorId id)
    {
        if (id.Key >> 32 != _mount || _functions.Length == 0)
        {
            return false;
        }
        var query = (delegate* unmanaged[Cdecl]<ulong, byte*, int>)Function(ActorIsValidSlot);
        byte valid;
        if (query(id.Key, &valid) != 0)
        {
            throw new InvalidOperationException("UE could not query this actor.");
        }
        if (valid == 0)
        {
            _proxies.Remove(id);
        }
        return valid != 0;
    }

    internal void Destroy(ActorId id)
    {
        var destroy = (delegate* unmanaged[Cdecl]<ulong, int>)Function(DestroyActorSlot);
        AActor.Check(destroy(id.Key));
        _proxies.Remove(id);
    }

    private AActor GetProxy(ActorId id)
    {
        if (_proxies.TryGetValue(id, out var reference) && reference.TryGetTarget(out var actor))
        {
            return actor;
        }

        // A native owner can destroy an actor without a managed call.
        if (_proxies.Count >= _nextSweep)
        {
            foreach (var entry in _proxies)
            {
                if (!entry.Value.TryGetTarget(out _))
                {
                    _proxies.Remove(entry.Key);
                }
            }
            _nextSweep = Math.Max(64, _proxies.Count * 2);
        }
        actor = new AActor(this, id);
        _proxies[id] = new WeakReference<AActor>(actor);
        return actor;
    }
}
