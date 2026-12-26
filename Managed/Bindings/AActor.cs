namespace Orbit.Bindings;

public unsafe partial class AActor : ActorBehavior
{
    private ActorWorld? _attached;
    private ActorWorld _world
    {
        get
        {
            if (_attached == null) throw new InvalidOperationException("An actor needs a live UE instance.");
            // Native proxies survive a reload. A retired behavior must not use the same
            // actor key to reach the replacement's components, even from cancellation.
            ObjectDisposedException.ThrowIf(NativeActor != null && Access is not { IsCurrent: true }, this);
            return _attached;
        }
    }
    public ActorId Id { get; private set; }
    public ActorWorld World
    {
        get { return _world; }
    }

    protected AActor()
    {
    }

    internal AActor(ActorWorld world, ActorId id)
    {
        _attached = world;
        Id = id;
    }

    internal sealed override void Attach(AActor actor)
    {
        base.Attach(actor);
        _attached = actor._world;
        Id = actor.Id;
    }

    public bool IsValid()
    {
        return _attached != null && (NativeActor == null || Access is { IsCurrent: true }) &&
            _attached.IsValid(Id);
    }

    /// <summary>Resolve this UE actor's current managed class, including a Blueprint subclass.
    /// Returns null before binding or after EndPlay. Retain the actor proxy across reloads, not this result.</summary>
    public TActor? GetScript<TActor>() where TActor : AActor
    {
        if (!IsValid()) return null;
        return _world.ActorScripts?.GetValueOrDefault(Id.Key) is TActor { Access.Enabled: true } script
            ? script : null;
    }

    /// <summary>UE invokes this override. The base call forwards the active event, instigator and causer to AActor.</summary>
    public virtual float TakeDamage(float damage)
    {
        return Native.CallParentDamage(damage);
    }

    public void Destroy()
    {
        _world.Destroy(Id);
    }

    public string GetClassPath()
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, char*, int, int>)_world.Function(ActorWorld.GetActorClassPathSlot);
        const int capacity = 1024;
        char* text = stackalloc char[capacity];
        int length = call(Id.Key, text, capacity);
        if (length < 0)
        {
            Check(length);
        }
        if (length > capacity)
        {
            throw new InvalidOperationException("UE returned a class path longer than the supported object path.");
        }
        return new string(text, 0, length);
    }

    public USceneComponent? GetRootComponent()
    {
        return ResolveComponent(null);
    }

    /// <summary>Resolve a live component on this actor. A present component with the wrong type is an error.</summary>
    public T? FindComponentByName<T>(string name) where T : UActorComponent
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(name);
        if (name.Length >= 1024 || name.Contains('\0') || name.Equals("None", StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Expected a UE component name other than None.", nameof(name));
        if (typeof(T).Assembly != typeof(UActorComponent).Assembly)
            throw new NotSupportedException("Use a native component type and GetScript<T>() for managed scripts.");
        var find = (delegate* unmanaged[Cdecl]<ulong, char*, int, ulong*, int>)_world.Function(ActorWorld.FindNamedComponentSlot);
        ulong key;
        fixed (char* text = name)
        {
            Check(find(Id.Key, text, name.Length, &key));
        }
        if (key == 0) return null;
        var component = _world.GetComponentProxy(key);
        return component as T ?? throw new InvalidCastException(
            $"{GetClassPath()}.{name} is {component.GetType().Name}, expected {typeof(T).Name}.");
    }

    protected T GetBoundComponent<T>(string name) where T : UActorComponent =>
        FindComponentByName<T>(name) ?? throw new InvalidOperationException(
            $"Missing required component {GetClassPath()}.{name} ({typeof(T).Name}).");

    public USceneComponent? FindSceneComponent(string name)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(name);
        if (name.Length > 1023 || name.Contains('\0'))
        {
            throw new ArgumentException("Expected a UE component name.", nameof(name));
        }
        return ResolveComponent(name);
    }

    private USceneComponent? ResolveComponent(string? name)
    {
        var find = (delegate* unmanaged[Cdecl]<ulong, char*, int, ulong*, int>)_world.Function(ActorWorld.FindSceneComponentSlot);
        ulong key;
        fixed (char* text = name)
        {
            Check(find(Id.Key, text, name?.Length ?? 0, &key));
        }
        return key == 0 ? null : _world.GetComponentProxy<USceneComponent>(key);
    }

    internal static void Check(int result)
    {
        if (result == -1)
        {
            throw new ObjectDisposedException(nameof(AActor), "The actor or an actor argument is no longer valid.");
        }
        if (result == -3)
        {
            throw new NotSupportedException("This operation is not supported for an external actor.");
        }
        if (result == -5)
        {
            throw new InvalidOperationException("Could not start the Blueprint's C# script. Check its ScriptType and BeginPlay.");
        }
        if (result != 0)
        {
            throw new InvalidOperationException($"UE rejected the actor operation ({result}).");
        }
    }

    private FVector ReadVector(int slot)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, int>)_world.Function(slot);
        FVector value;
        Check(call(Id.Key, &value));
        return value;
    }

    private void WriteVector(int slot, FVector value)
    {
        value.Validate();
        var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, int>)_world.Function(slot);
        Check(call(Id.Key, &value));
    }

    private bool ReadBool(int slot)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, byte*, int>)_world.Function(slot);
        byte value;
        Check(call(Id.Key, &value));
        return value != 0;
    }

    private void WriteBool(int slot, bool value)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, byte, int>)_world.Function(slot);
        Check(call(Id.Key, value ? (byte)1 : (byte)0));
    }

    private AActor? ReadActor(int slot)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, ulong*, int>)_world.Function(slot);
        ulong key;
        Check(call(Id.Key, &key));
        return key == 0 ? null : _world.FindActor(new ActorId(key));
    }

    private void WriteActor(int slot, AActor? actor)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, ulong, int>)_world.Function(slot);
        Check(call(Id.Key, actor?.Id.Key ?? 0));
    }

    private bool Rotate(int slot, FRotator rotation, bool teleportPhysics)
    {
        rotation.Validate();
        var call = (delegate* unmanaged[Cdecl]<ulong, FRotator*, byte, byte*, int>)_world.Function(slot);
        byte result;
        Check(call(Id.Key, &rotation, teleportPhysics ? (byte)1 : (byte)0, &result));
        return result != 0;
    }

    private void WriteFloat(int slot, float value)
    {
        if (!float.IsFinite(value))
        {
            throw new ArgumentOutOfRangeException(nameof(value));
        }
        var call = (delegate* unmanaged[Cdecl]<ulong, float, int>)_world.Function(slot);
        Check(call(Id.Key, value));
    }

    private float ReadFloat(int slot, AActor other)
    {
        ArgumentNullException.ThrowIfNull(other);
        var call = (delegate* unmanaged[Cdecl]<ulong, ulong, float*, int>)_world.Function(slot);
        float value;
        Check(call(Id.Key, other.Id.Key, &value));
        return value;
    }
}
