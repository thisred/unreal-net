namespace Orbit.Bindings;

/// <summary>A non-owning handle. Resolve on the game thread. Neither a UE object nor a gameplay DLL is rooted.</summary>
public readonly struct TWeakObjectPtr<T> where T : class
{
    private readonly WeakReference<ActorWorld>? _world;
    private readonly ulong _key;

    internal TWeakObjectPtr(ActorWorld world, ulong key)
    {
        _world = key == 0 ? null : world.WeakHandle;
        _key = key;
    }

    public TWeakObjectPtr(T? value)
    {
        if (value is null) return;
        switch (value)
        {
            case AActor actor:
                ObjectDisposedException.ThrowIf(actor.Access is { IsCurrent: false } || !actor.IsValid(), actor);
                this = new(actor.World, actor.Id.Key);
                break;
            case UActorComponent part:
                ObjectDisposedException.ThrowIf(!part.IsValid(), part);
                this = new(part.World, part.NativeKey);
                break;
            case UObject obj:
                ObjectDisposedException.ThrowIf(!obj.IsValid(), obj);
                this = new(obj.WeakWorld, obj.GetNativeKey(obj.WeakWorld));
                break;
            default:
                throw new ArgumentException("Expected a UE actor, component or object.", nameof(value));
        }
    }

    public bool IsNull => _key == 0;
    public bool IsValid() => Get() != null;

    public T? Get()
    {
        if (_world == null || !_world.TryGetTarget(out var world) || !world.IsConnected) return null;
        if (typeof(T).IsAssignableTo(typeof(AActor)))
        {
            var id = new ActorId(_key);
            if (typeof(T) == typeof(AActor)) return world.FindActor(id) as T;
            return world.IsValid(id) && world.ActorScripts?.GetValueOrDefault(_key) is T actor &&
                actor is AActor { Access.IsCurrent: true } ? actor : null;
        }
        if (typeof(T).IsAssignableTo(typeof(UActorComponent)))
        {
            if (!world.IsComponentValid(_key)) return null;
            if (typeof(T).Assembly == typeof(UActorComponent).Assembly)
                return world.GetComponentProxy(_key) as T;
            return world.ComponentScripts?.Find(_key) is T part &&
                part is UActorComponent { Access.IsCurrent: true } ? part : null;
        }
        return world.ReadValue<NativeObjectKind>(ActorWorld.ObjectKindSlot, _key) == NativeObjectKind.Invalid
            ? null : world.GetObjectProxy<UObject>(_key) as T;
    }

    internal ulong KeyIn(ActorWorld world)
    {
        if (_world == null) return 0;
        if (!_world.TryGetTarget(out var owner) || !ReferenceEquals(owner, world))
            throw new ArgumentException("The weak reference belongs to a different UE world.");
        return IsValid() ? _key : 0;
    }
}

public sealed partial class ActorWorld
{
    internal WeakReference<ActorWorld> WeakHandle => field ??= new(this);
}

internal sealed unsafe partial class ScriptAccess
{
    internal ActorWorld WeakWorld => world;
}

public abstract partial class ActorBehavior
{
    protected TWeakObjectPtr<T> ReadWeak<T>(string name) where T : class => new ScriptValue(Native, name).ReadWeak<T>();
    protected void WriteWeak<T>(string name, TWeakObjectPtr<T> value) where T : class => new ScriptValue(Native, name).WriteWeak(value);
}

public abstract partial class UObject
{
    internal ActorWorld WeakWorld => _world;
    protected TWeakObjectPtr<T> ReadWeak<T>(string name) where T : class => new ScriptValue(Native, name).ReadWeak<T>();
    protected void WriteWeak<T>(string name, TWeakObjectPtr<T> value) where T : class => new ScriptValue(Native, name).WriteWeak(value);
}

public readonly unsafe partial struct ScriptValue
{
    internal TWeakObjectPtr<T> ReadWeak<T>() where T : class
    {
        ulong key;
        ReadExact(ScriptValueKind.Weak, &key, 1);
        return new(_access.WeakWorld, key);
    }

    internal void WriteWeak<T>(TWeakObjectPtr<T> value) where T : class
    {
        ulong key = value.KeyIn(_access.WeakWorld);
        WriteBuffer(ScriptValueKind.Weak, &key, 1);
    }
}
