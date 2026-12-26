namespace Orbit.Bindings;

/// <summary>UE owns the native instance. Each active managed world binds its own proxy.</summary>
public abstract class USubsystem : UObject
{
    private protected USubsystem() { }

    /// <summary>Called when this proxy becomes active in a managed game world.</summary>
    public virtual void OnWorldStart() { }

    /// <summary>Called before this proxy leaves the active managed world.</summary>
    public virtual void OnWorldStop() { }
}

/// <summary>One native instance per game world.</summary>
[NativeObjectBase("Subsystems/WorldSubsystem.h")]
public abstract class UWorldSubsystem : USubsystem { }

/// <summary>One native instance per game instance. UE can retain its properties across map changes.</summary>
[NativeObjectBase("Subsystems/GameInstanceSubsystem.h")]
public abstract class UGameInstanceSubsystem : USubsystem { }

/// <summary>One native instance per local player.</summary>
[NativeObjectBase("Subsystems/LocalPlayerSubsystem.h")]
public abstract class ULocalPlayerSubsystem : USubsystem { }

public sealed unsafe partial class ActorWorld
{
    /// <summary>
    /// Gets the current world's UE-owned instance of a concrete managed subsystem.
    /// Local player subsystems use the first local player. Returns null when the scope is unavailable.
    /// </summary>
    public T? GetSubsystem<T>() where T : USubsystem => (T?)ResolveSubsystem(typeof(T));

    internal USubsystem? ResolveSubsystem(Type type)
    {
        if (!IsConnected || _mount == 0 || ObjectScope is not { } scope) return null;
        string prefix = type.IsSubclassOf(typeof(UWorldSubsystem)) ? "subsystem:world:" :
            type.IsSubclassOf(typeof(UGameInstanceSubsystem)) ? "subsystem:game:" :
            type.IsSubclassOf(typeof(ULocalPlayerSubsystem)) ? "subsystem:local:" :
            throw new ArgumentException("Expected a concrete managed world, game instance or local player subsystem.", nameof(type));
        // Reuse the object registry and ABI. Only the non-creating lookup accepts a scope prefix.
        string route = prefix + scope.CheckObjectType(type);
        var find = (delegate* unmanaged[Cdecl]<uint, char*, int, ulong*, int>)Function(NewManagedObjectSlot, recoverySafe: true);
        ulong key;
        fixed (char* text = route)
        {
            int result = find(_mount, text, route.Length, &key);
            if (result == -1) return null;
            if (result == -4) throw new InvalidOperationException($"No matching native subsystem for {type.FullName}. Rebuild the project.");
            AActor.Check(result);
        }
        if (key == 0) return null;
        var proxy = GetObjectProxy<USubsystem>(key);
        if (proxy?.GetType() != type)
            throw new InvalidOperationException($"UE returned an unexpected subsystem for {type.FullName}.");
        scope.ActivateSubsystem?.Invoke(proxy);
        return proxy;
    }
}
