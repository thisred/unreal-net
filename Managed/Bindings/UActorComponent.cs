namespace Orbit.Bindings;

public unsafe partial class UActorComponent : ActorBehavior
{
    private ActorWorld? _attached;
    private protected ulong _key { get; private set; }
    private protected ActorWorld _world
    {
        get
        {
            if (_attached == null) throw new InvalidOperationException("A component needs a live UE instance.");
            ObjectDisposedException.ThrowIf(NativeActor != null && Access is not { IsCurrent: true }, this);
            return _attached;
        }
    }

    public ActorWorld World => _world;
    public AActor Owner
    {
        get
        {
            if (NativeActor == null)
                return GetOwner() ?? throw new InvalidOperationException("The component has no owner.");
            ObjectDisposedException.ThrowIf(Access is not { IsCurrent: true }, this);
            return NativeActor;
        }
    }

    protected UActorComponent() { }

    internal ulong NativeKey
    {
        get { return _key; }
    }

    internal ulong GetNativeKey(ActorWorld world)
    {
        if (!ReferenceEquals(_world, world))
        {
            throw new ArgumentException("The component belongs to a different world.", nameof(world));
        }
        return _key;
    }

    internal UActorComponent(ActorWorld world, ulong key)
    {
        _attached = world;
        _key = key;
    }

    internal void BindComponent(ulong key)
    {
        _attached = NativeActor.World;
        _key = key;
        if (!IsValid() || GetOwner()?.Id != NativeActor.Id)
            throw new InvalidDataException($"Invalid component or owner for {GetType().Name}.");
    }

    internal static UActorComponent CreateProxy(ActorWorld world, ulong key)
    {
        ushort kind = world.ReadValue<ushort>(ActorWorld.ComponentKindSlot, key);
        return ComponentTypes.Create(world, key, kind);
    }

    public bool IsValid()
    {
        return _attached != null && (NativeActor == null || Access is { IsCurrent: true }) &&
            _attached.IsComponentValid(_key);
    }

    /// <summary>Resolve a stable UE component proxy to its active script in this version of the game.</summary>
    public TComponent? GetScript<TComponent>() where TComponent : UActorComponent
    {
        return IsValid() && _world.ComponentScripts?.Find(_key) is TComponent { Access.Enabled: true } script
            ? script : null;
    }

    /// <summary>Add a UE component tag. Returns false if the tag already exists.</summary>
    public bool AddComponentTag(string tag) => UpdateComponentTag(tag, true);

    /// <summary>Remove all occurrences of a UE component tag. Returns false if it was absent.</summary>
    public bool RemoveComponentTag(string tag) => UpdateComponentTag(tag, false);

    /// <summary>Disable navigation updates before assigning geometry to a decorative component.</summary>
    public void SetCanEverAffectNavigation(bool enabled)
    {
        var set = (delegate* unmanaged[Cdecl]<ulong, byte, int>)_world.Function(ActorWorld.SetNavigationRelevanceSlot);
        Check(set(_key, enabled ? (byte)1 : (byte)0));
    }

    private bool UpdateComponentTag(string tag, bool add)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(tag);
        if (tag.Length > 1023 || tag.Contains('\0') || tag.Equals("None", StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Expected a non-empty UE component tag other than None.", nameof(tag));
        var update = (delegate* unmanaged[Cdecl]<ulong, char*, int, byte, byte*, int>)_world.Function(ActorWorld.UpdateComponentTagSlot);
        byte changed;
        fixed (char* text = tag)
        {
            int status = update(_key, text, tag.Length, add ? (byte)1 : (byte)0, &changed);
            if (status == -2) throw new ArgumentException("Invalid UE component tag.", nameof(tag));
            Check(status);
        }
        return changed != 0;
    }

    public string GetName()
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, char*, int, int>)_world.Function(ActorWorld.GetComponentNameSlot);
        const int capacity = 1040;
        char* text = stackalloc char[capacity];
        int length = call(_key, text, capacity);
        if (length < 0)
        {
            Check(length);
        }
        if (length > capacity)
        {
            throw new InvalidOperationException("UE returned a name longer than the supported component name.");
        }
        return new string(text, 0, length);
    }

    private protected static void Check(int result)
    {
        if (result == -1)
        {
            throw new ObjectDisposedException(nameof(UActorComponent), "The component or its owner is no longer valid.");
        }
        if (result == -3)
        {
            throw new NotSupportedException("The component's owner is not registered in this world.");
        }
        if (result != 0)
        {
            throw new InvalidOperationException($"UE rejected the component operation ({result}).");
        }
    }

    private protected bool ReadBool(int slot)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, byte*, int>)_world.Function(slot);
        byte value;
        Check(call(_key, &value));
        return value != 0;
    }

    private protected FVector ReadVector(int slot)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, int>)_world.Function(slot);
        FVector value;
        Check(call(_key, &value));
        return value;
    }

    private protected void WriteVector(int slot, FVector value)
    {
        value.Validate();
        var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, int>)_world.Function(slot);
        Check(call(_key, &value));
    }
}
