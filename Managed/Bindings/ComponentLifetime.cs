namespace Orbit.Bindings;

/// <summary>Opaque identity within a mounted world. Can be stored in script state across DLL replacements.</summary>
public readonly record struct ComponentId
{
    internal ulong Key { get; }

    internal ComponentId(ulong key)
    {
        Key = key;
    }
}

public unsafe partial class AActor
{
    /// <summary>Create and register a supported component. Scene components attach to the existing root.</summary>
    public T AddComponent<T>() where T : UActorComponent
    {
        var componentClass = TSubclassOf<UActorComponent>.Of<T>();
        return (T)(componentClass.ManagedName is { } name ? AddManagedComponent(name, typeof(T)) : AddComponent(componentClass));
    }

    /// <summary>Use the same name and class on all peers for a locally constructed network reference, e.g. a movement base.</summary>
    public T AddComponent<T>(string stableName) where T : UActorComponent
    {
        ArgumentException.ThrowIfNullOrEmpty(stableName);
        var componentClass = TSubclassOf<UActorComponent>.Of<T>();
        if (componentClass.ManagedName != null)
            throw new NotSupportedException("Stable construction names apply to native components only.");
        var call = (delegate* unmanaged[Cdecl]<ulong, ushort, char*, int, ulong*, int>)_world.Function(ActorWorld.AddNamedComponentSlot);
        ulong key;
        int result;
        fixed (char* name = stableName)
            result = call(Id.Key, componentClass.Kind, name, stableName.Length, &key);
        if (result == -4)
            throw new ArgumentException("Use a unique name of 1-128 ASCII letters, digits or underscores.", nameof(stableName));
        if (result == -3) throw new NotSupportedException("This component does not support runtime creation.");
        if (result == -2) throw new InvalidOperationException("UE could not register the component.");
        Check(result);
        return (T)_world.GetComponentProxy(key);
    }

    public UActorComponent AddComponent(TSubclassOf<UActorComponent> componentClass)
    {
        if (componentClass.ManagedName is { } name) return AddManagedComponent(name, null);
        ushort kind = componentClass.Kind;
        var call = (delegate* unmanaged[Cdecl]<ulong, ushort, ulong*, int>)_world.Function(ActorWorld.AddComponentSlot);
        ulong key;
        int result = call(Id.Key, kind, &key);
        if (result == -3)
        {
            throw new NotSupportedException("This component class is not available for runtime creation.");
        }
        if (result == -2)
        {
            throw new InvalidOperationException("UE could not register the component. Scene components require a live root.");
        }
        Check(result);
        return _world.GetComponentProxy(key);
    }

    private UActorComponent AddManagedComponent(string name, Type? expected)
    {
        if (_world.IsReloading || _world.ObjectScope is not { Writable: true } scope ||
            (NativeActor != null && Access is not { Enabled: true }))
            throw new InvalidOperationException("Cannot add a managed component outside an active gameplay version.");
        var type = scope.ResolveComponent(name);
        if (type.IsAbstract || (expected != null && expected != type))
            throw new ArgumentException("Expected a concrete component class in the current gameplay version.");
        var call = (delegate* unmanaged[Cdecl]<ulong, char*, int, ulong*, int>)_world.Function(ActorWorld.AddManagedComponentSlot);
        ulong key;
        int status;
        fixed (char* text = name) status = call(Id.Key, text, name.Length, &key);
        if (status == -4) throw new TypeLoadException($"No generated UE component class for {name}. Rebuild the project.");
        if (status == -3) throw new NotSupportedException($"Cannot create {name} on this actor.");
        Check(status);
        // Registration synchronously enters BeginPlay and publishes the concrete script.
        var component = _world.FindComponentScript(Id.Key, key);
        if (component == null || component.GetType() != type || component.Access is not { Enabled: true })
            throw new InvalidOperationException($"UE did not bind the new {name} component.");
        return component;
    }

    /// <summary>Return null if the component has expired, belongs to another actor or has the wrong type.</summary>
    public T? FindComponent<T>(ComponentId id) where T : UActorComponent
    {
        if (typeof(T).Assembly != typeof(UActorComponent).Assembly)
            return _world.FindComponentScript(Id.Key, id.Key) as T;
        if (!_world.IsComponentValid(id.Key))
        {
            return null;
        }
        return _world.GetComponentProxy(id.Key) is T component && component.GetOwner()?.Id == Id ? component : null;
    }
}

public unsafe partial class UActorComponent
{
    public ComponentId Id
    {
        get { return new ComponentId(_key); }
    }

    /// <summary>Destroy a component created with AddComponent. Remove or reparent its children first.</summary>
    public void DestroyComponent()
    {
        var world = _world;
        // A stable proxy can point to the same component as a candidate script.
        // Neither may destroy a live subobject before the version switch commits.
        if (world.IsReloading || world.ObjectScope is { Writable: false } ||
            (NativeActor != null && Access is not { Enabled: true }))
            throw new InvalidOperationException("Cannot destroy a component during script recovery.");
        var call = (delegate* unmanaged[Cdecl]<ulong, int>)world.Function(ActorWorld.DestroyComponentSlot);
        int result = call(_key);
        if (result == -3)
        {
            throw new NotSupportedException("Only components created by AddComponent can be destroyed.");
        }
        if (result == -4)
        {
            throw new InvalidOperationException("A root component or a component with attached children cannot be destroyed.");
        }
        Check(result);
    }
}

public sealed unsafe partial class ActorWorld
{
    internal bool IsComponentValid(ulong key)
    {
        if (key >> 32 != _mount || !IsConnected)
        {
            return false;
        }
        return ReadValue<byte>(ComponentIsValidSlot, key) != 0;
    }
}
