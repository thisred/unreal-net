namespace Orbit.Bindings;

public readonly record struct ActorId
{
    internal ulong Key { get; }

    internal ActorId(ulong key)
    {
        Key = key;
    }

    public override string ToString()
    {
        return Key.ToString("X16");
    }
}

public sealed unsafe partial class ActorWorld
{
    public const ulong Schema = OrbitPanel.Schema;

    private readonly uint _mount;
    internal uint BindingMount => _mount;
    private readonly int _thread = Environment.CurrentManagedThreadId;
    private readonly ProxyCache<ActorId, AActor> _actors = new(CreateActorProxy);
    private readonly ProxyCache<ulong, UActorComponent> _components = new(UActorComponent.CreateProxy);
    private readonly ProxyCache<ulong, UObject> _objects = new(UObject.CreateProxy);
    private readonly Dictionary<ulong, ActorClass> _classes = [];
    internal IReadOnlyDictionary<ulong, AActor>? ActorScripts { get; set; }
    internal ComponentScriptRegistry? ComponentScripts { get; set; }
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
        CancelPendingWork();
        _functions = [];
        ActorScripts = null;
        ComponentScripts = null;
        ObjectScope = null;
        _actors.Clear();
        _components.Clear();
        _objects.Clear();
        _classes.Clear();
    }

    // A replacement can still be rejected until its validation callbacks finish.
    // Unknown slots fail closed. Multi-purpose slots opt in only on read or
    // host cleanup paths, never merely because their receiver is a native proxy.
    private static bool RecoveryQuery(int slot) => slot is
        ActorIsValidSlot or ComponentIsValidSlot or FindSceneComponentSlot or FindNamedComponentSlot or
        GetActorClassPathSlot or ReadScriptValueSlot or ComponentKindSlot or ObjectKindSlot or
        GetObjectNameSlot or GetObjectClassPathSlot or GetObjectPathSlot or GetComponentNameSlot or
        GetStaticMeshSlot or ReadWorldClockSlot or ReadInputKeySlot or ReadPlayerViewSlot or
        GetPlayerPawnSlot or FindActorByTagSlot or QueryCollisionSlot or PlayerActorKindSlot or
        ReadLocalControllerSlot or ReadPossessionSlot or ReadControlRotationSlot or ReadPawnControlSlot or
        CharacterBodySlot or ReadCharacterMovementStateSlot or ReadHudSizeSlot or HasLaunchFlagSlot or
        GetSavedDirectorySlot or ReadActorClassPropertySlot or ReadMapPackageNameSlot or ReadManagedObjectTypeSlot or
        ReadDataTableSlot or PrimaryAssetPathSlot or GetActorLocationsSlot or ProjectNavigationSlot or
        NewScriptFrameSlot or TransferScriptArgumentSlot or DeleteScriptFrameSlot or
        LoadAssetSlot or LoadActorClassSlot or BeginLoadAssetSlot or BeginPrimaryAssetSlot or PollLoadAssetSlot or ReleaseLoadAssetSlot or
        UnbindInputActionSlot or RemoveInputMappingSlot || GeneratedRecoveryQuery(slot);

    // An awaited callback can carry a retired context back to the game thread
    // after EndReload has already resumed the winning schedule.
    internal bool RejectWorldWrites => IsReloading ||
        _invocation.Value is { Schedule.Closed: true } old && !ReferenceEquals(old.Schedule, _schedule);

    internal nint Function(int slot, bool recoverySafe = false)
    {
        if (Environment.CurrentManagedThreadId != _thread)
        {
            throw new InvalidOperationException("Access actors on the game thread.");
        }
        ObjectDisposedException.ThrowIf(_functions.Length == 0, this);
        if (WidgetHandle.World is { } current && !ReferenceEquals(current, this))
            throw new InvalidOperationException("Cannot access another UE game world from the current callback.");
        if (!recoverySafe && RejectWorldWrites && !RecoveryQuery(slot))
            throw new InvalidOperationException($"UE operation {slot} is not available during read-only reload validation or after retirement. Defer changes to OnReloadCommitted.");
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
        if (typeof(TActor).IsAbstract)
            throw new ArgumentException($"Cannot spawn abstract Actor {typeof(TActor).FullName}. Choose a concrete subclass.", nameof(TActor));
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
            if (result == -3)
            {
                throw new NotSupportedException("UE creates the GameMode, GameState, PlayerState and player controllers. Select their classes in the game settings or GameMode.");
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

    public UMaterialInterface LoadMaterial(string path)
    {
        return Load<UMaterialInterface>(path);
    }

    /// <summary>Synchronously load a cooked asset by package or object path. Use UObject for untyped assets.
    /// The proxy is borrowed. Assign the asset to a UE owner to retain it across native GC.</summary>
    public T Load<T>(string path) where T : UObject
    {
        ulong key = StartAssetLoad<T>(path, LoadAssetSlot);
        return GetObjectProxy<T>(key) ?? throw new InvalidOperationException("UE returned no asset.");
    }

    /// <summary>Resolve a registered primary asset through UE, including assets in mounted plugin content.</summary>
    public T LoadPrimaryAsset<T>(FPrimaryAssetId id) where T : UObject
    {
        string path = GetPrimaryAssetPath(id) ?? throw new FileNotFoundException($"Unknown primary asset {id}.");
        ulong key = StartAssetLoad<T>(path, LoadAssetSlot, primary: true);
        return GetObjectProxy<T>(key) ?? throw new InvalidOperationException("UE returned no asset.");
    }

    private ulong StartAssetLoad<T>(string path, int slot, bool primary = false) where T : UObject
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        if ((!primary && !path.StartsWith("/Game/", StringComparison.Ordinal) && !path.StartsWith("/Engine/", StringComparison.Ordinal)) ||
            path.Length > 1023 || path.Contains('\0'))
        {
            throw new ArgumentException("Expected an asset path like /Game/Models/Ship or /Game/Models/Ship.Ship.", nameof(path));
        }
        var kind = UObject.AssetKind<T>();
        var load = (delegate* unmanaged[Cdecl]<uint, byte, char*, int, ulong*, int>)Function(slot);
        ulong key;
        fixed (char* text = path)
        {
            int result = load(_mount, (byte)kind, text, path.Length, &key);
            if (result == -2)
            {
                throw new ArgumentException("Invalid UE asset path.", nameof(path));
            }
            if (result == -4)
            {
                throw new TypeLoadException($"Could not load {typeof(T).Name} at '{path}'. Check the asset type and cooked assets.");
            }
            AActor.Check(result);
        }
        if (key >> 32 != _mount)
        {
            throw new InvalidOperationException("UE returned an asset or request outside this world.");
        }
        return key;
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
