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
        return (T)AddComponent(TSubclassOf<UActorComponent>.Of<T>());
    }

    public UActorComponent AddComponent(TSubclassOf<UActorComponent> componentClass)
    {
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

    /// <summary>Return null if the component has expired, belongs to another actor or has the wrong type.</summary>
    public T? FindComponent<T>(ComponentId id) where T : UActorComponent
    {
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
        var call = (delegate* unmanaged[Cdecl]<ulong, int>)_world.Function(ActorWorld.DestroyComponentSlot);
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
