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
    private readonly ProxyCache<ActorId, AActor> _actors = new(static (world, id) => new AActor(world, id));
    private readonly ProxyCache<ulong, UActorComponent> _components = new(UActorComponent.CreateProxy);
    private readonly ProxyCache<ulong, UObject> _objects = new(UObject.CreateProxy);
    private readonly Dictionary<ulong, ActorClass> _classes = [];
    private nint[] _functions;

    internal bool IsConnected
    {
        get { return _functions.Length != 0; }
    }

    internal ActorWorld(uint mount, ReadOnlySpan<nint> functions)
    {
        _mount = mount;
        _functions = functions.ToArray();
    }

    internal void Disconnect()
    {
        _functions = [];
        _actors.Clear();
        _components.Clear();
        _objects.Clear();
        _classes.Clear();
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

    internal T ReadValue<T>(int slot, ulong key) where T : unmanaged
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, void*, int>)Function(slot);
        T value;
        AActor.Check(call(key, &value));
        return value;
    }

    internal bool QueryName(int slot, ulong key, string name)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(name);
        if (name.Length > 1023 || name.Contains('\0'))
        {
            throw new ArgumentException("Expected a UE name.", nameof(name));
        }
        var call = (delegate* unmanaged[Cdecl]<ulong, char*, int, byte*, int>)Function(slot);
        byte result;
        fixed (char* text = name)
        {
            AActor.Check(call(key, text, name.Length, &result));
        }
        return result != 0;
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
        return _actors.Get(this, new ActorId(key));
    }

    /// <summary>Synchronously loads a cooked Actor Blueprint using its full generated class path.</summary>
    public ActorClass LoadActorClass(string path)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        if (!path.StartsWith("/Game/", StringComparison.Ordinal) ||
            !path.EndsWith("_C", StringComparison.Ordinal) || path.Contains('\0'))
        {
            throw new ArgumentException("Expected a generated class path like /Game/Actors/BP_Ship.BP_Ship_C.", nameof(path));
        }
        return ResolveClass(path);
    }

    /// <summary>Spawn a generated native actor. Keep the stable proxy across reloads, never the versioned behavior.</summary>
    public AActor SpawnActor<TActor>(FVector position) where TActor : AActor
    {
        string name = typeof(TActor).FullName ?? throw new ArgumentException("Unknown actor type.");
        return SpawnActor(ResolveClass("managed:" + name), position);
    }

    private ActorClass ResolveClass(string path)
    {
        var load = (delegate* unmanaged[Cdecl]<uint, char*, int, ulong*, int>)Function(LoadActorClassSlot);
        ulong key;
        fixed (char* text = path)
        {
            int result = load(_mount, text, path.Length, &key);
            if (result == -2)
            {
                throw new ArgumentException("Invalid Blueprint class path.", nameof(path));
            }
            if (result == -4)
            {
                throw new TypeLoadException($"Could not load a spawnable Actor at '{path}'. Check the generated classes and cooked assets.");
            }
            AActor.Check(result);
        }
        if (key >> 32 != _mount)
        {
            throw new InvalidOperationException("UE returned a class outside the current world.");
        }
        if (!_classes.TryGetValue(key, out var type))
        {
            type = new ActorClass(this, key, path);
            _classes.Add(key, type);
        }
        return type;
    }

    public AActor SpawnActor(ActorClass type, FVector position)
    {
        ArgumentNullException.ThrowIfNull(type);
        if (!ReferenceEquals(type.World, this))
        {
            throw new ArgumentException("The class belongs to a different world.", nameof(type));
        }
        position.Validate();
        var spawn = (delegate* unmanaged[Cdecl]<ulong, FVector*, ulong*, int>)Function(SpawnActorSlot);
        ulong key;
        AActor.Check(spawn(type.Key, &position, &key));
        if (key >> 32 != _mount)
        {
            throw new InvalidOperationException("UE returned an actor outside the current world.");
        }
        return _actors.Get(this, new ActorId(key));
    }

    public AActor? FindActor(ActorId id)
    {
        return IsValid(id) ? _actors.Get(this, id) : null;
    }

    /// <summary>Synchronously loads a cooked material by its full asset path. UE must retain it across native GC.</summary>
    public UMaterialInterface LoadMaterial(string path)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        if ((!path.StartsWith("/Game/", StringComparison.Ordinal) && !path.StartsWith("/Engine/", StringComparison.Ordinal)) ||
            path.Contains('\0'))
        {
            throw new ArgumentException("Expected a material path like /Game/Materials/M_Ship.M_Ship.", nameof(path));
        }
        var load = (delegate* unmanaged[Cdecl]<uint, char*, int, ulong*, int>)Function(LoadMaterialSlot);
        ulong key;
        fixed (char* text = path)
        {
            int result = load(_mount, text, path.Length, &key);
            if (result == -2)
            {
                throw new ArgumentException("Invalid material asset path.", nameof(path));
            }
            if (result == -4)
            {
                throw new TypeLoadException($"Could not load a material at '{path}'. Check the asset type and cooked assets.");
            }
            AActor.Check(result);
        }
        return GetObjectProxy<UMaterialInterface>(key) ?? throw new InvalidOperationException("UE returned no material.");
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
            _actors.Remove(id);
        }
        return valid != 0;
    }

    internal void Destroy(ActorId id)
    {
        var destroy = (delegate* unmanaged[Cdecl]<ulong, int>)Function(DestroyActorSlot);
        AActor.Check(destroy(id.Key));
        _actors.Remove(id);
    }

    internal UActorComponent GetComponentProxy(ulong key)
    {
        if (key >> 32 != _mount)
        {
            throw new InvalidOperationException("UE returned a component outside the current world.");
        }
        return _components.Get(this, key);
    }

    internal T GetComponentProxy<T>(ulong key) where T : UActorComponent
    {
        return GetComponentProxy(key) as T ?? throw new InvalidCastException($"Expected a UE component of type {typeof(T).Name}.");
    }

    internal T? GetObjectProxy<T>(ulong key) where T : UObject
    {
        if (key == 0)
        {
            return null;
        }
        if (key >> 32 != _mount)
        {
            throw new InvalidOperationException("UE returned an object outside the current world.");
        }
        return _objects.Get(this, key) as T ?? throw new InvalidCastException($"Expected a UE object of type {typeof(T).Name}.");
    }

    private sealed class ProxyCache<TKey, TProxy>(Func<ActorWorld, TKey, TProxy> create)
        where TKey : notnull where TProxy : class
    {
        private readonly Dictionary<TKey, WeakReference<TProxy>> _entries = [];
        private int _nextSweep = 64;

        internal void Clear()
        {
            _entries.Clear();
        }

        internal void Remove(TKey key)
        {
            _entries.Remove(key);
        }

        internal TProxy Get(ActorWorld world, TKey key)
        {
            if (_entries.TryGetValue(key, out var reference) && reference.TryGetTarget(out var proxy))
            {
                return proxy;
            }
            // A native owner can destroy an object without a managed call.
            if (_entries.Count >= _nextSweep)
            {
                foreach (var entry in _entries)
                {
                    if (!entry.Value.TryGetTarget(out _))
                    {
                        _entries.Remove(entry.Key);
                    }
                }
                _nextSweep = Math.Max(64, _entries.Count * 2);
            }
            proxy = create(world, key);
            _entries[key] = new WeakReference<TProxy>(proxy);
            return proxy;
        }
    }
}
