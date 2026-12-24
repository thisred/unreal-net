namespace Orbit.Bindings;

/// <summary>A built-in or managed component class. The default value is invalid.</summary>
public readonly struct TSubclassOf<T> where T : UActorComponent
{
    // Positive values are native kinds. Negative values select a managed name in this process.
    // Keep the selector unmanaged so existing AActor<TState> declarations still work.
    private readonly int _kind;
    internal string? ManagedName => _kind < 0 ? ComponentNames.Get(_kind) : null;

    private TSubclassOf(int kind)
    {
        _kind = kind;
    }

    public static TSubclassOf<T> Of<TDerived>() where TDerived : T
    {
        var type = typeof(TDerived);
        if (type.Assembly == typeof(UActorComponent).Assembly)
            return new TSubclassOf<T>(ComponentTypes.Kind<TDerived>());
        if (type.IsGenericType || type.FullName is not { Length: > 0 and < 1024 } name)
            throw new ArgumentException("Expected a generated UE component class.");
        return new TSubclassOf<T>(ComponentNames.Register(name));
    }

    internal ushort Kind
    {
        get
        {
            return _kind > 0 ? checked((ushort)_kind) : throw new ArgumentException("Specify a registered component class with Of<TDerived>().");
        }
    }
}

// Like a UE name, a selector can outlive the current DLL. Only store names, never collectible Types.
internal static class ComponentNames
{
    private static readonly Dictionary<string, int> Ids = new(StringComparer.Ordinal);
    private static readonly List<string> Names = [];

    internal static int Register(string name)
    {
        lock (Ids)
        {
            if (Ids.TryGetValue(name, out int id)) return id;
            Names.Add(name);
            return Ids[name] = -Names.Count;
        }
    }

    internal static string Get(int id)
    {
        lock (Ids) return Names[~id];
    }
}

internal readonly struct ComponentFilter
{
    internal ushort Kind { get; }
    internal string? Tag { get; }
    internal string? ManagedName { get; }

    internal ComponentFilter(TSubclassOf<UActorComponent> componentClass)
    {
        ManagedName = componentClass.ManagedName;
        if (ManagedName == null) Kind = componentClass.Kind;
    }

    internal ComponentFilter(TSubclassOf<UActorComponent> componentClass, string tag) : this(componentClass)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(tag);
        if (tag.Length > 1023 || tag.Contains('\0'))
        {
            throw new ArgumentException("A component tag must fit in a UE name and contain no embedded nulls.", nameof(tag));
        }
        Tag = tag;
    }
}

// Owned by one gameplay version. The ordered owner lists stay independent of dictionary
// slot reuse when a component is destroyed and another one is registered.
internal sealed class ComponentScriptRegistry
{
    private readonly Dictionary<ulong, UActorComponent> _byKey = [];
    private readonly Dictionary<ulong, List<(uint Id, UActorComponent Script)>> _byOwner = [];

    internal UActorComponent? Find(ulong key) => _byKey.GetValueOrDefault(key);
    internal List<(uint Id, UActorComponent Script)>? ForOwner(ulong owner) => _byOwner.GetValueOrDefault(owner);
    internal IEnumerable<(uint Id, UActorComponent Script)> Registrations => _byOwner.Values.SelectMany(list => list);

    internal void Add(uint id, UActorComponent component)
    {
        _byKey.Add(component.NativeKey, component);
        ulong owner = component.NativeActor.Id.Key;
        if (!_byOwner.TryGetValue(owner, out var list)) _byOwner.Add(owner, list = []);
        list.Add((id, component));
    }

    internal void Remove(UActorComponent component)
    {
        if (!ReferenceEquals(Find(component.NativeKey), component)) return;
        _byKey.Remove(component.NativeKey);
        ulong owner = component.NativeActor.Id.Key;
        var list = _byOwner[owner];
        for (int i = 0; i < list.Count; i++)
        {
            if (!ReferenceEquals(list[i].Script, component)) continue;
            list.RemoveAt(i);
            break;
        }
        if (list.Count == 0) _byOwner.Remove(owner);
    }
}

public sealed unsafe partial class ActorWorld
{
    internal UActorComponent? FindComponentScript(ulong owner, ulong key)
    {
        var script = ComponentScripts?.Find(key);
        return script != null && script.NativeActor.Id.Key == owner && script.IsValid() ? script : null;
    }

    private T? QueryComponentScripts<T>(ulong owner, string name, string? tag, List<T>? matches = null) where T : class
    {
        if (!IsValid(new ActorId(owner))) throw new ObjectDisposedException(nameof(AActor));
        if (ComponentScripts?.ForOwner(owner) is not { } entries) return null;
        var type = typeof(T) == typeof(UActorComponent) ? ActiveObjects.ResolveComponent(name) : null;
        foreach (var (_, component) in entries)
        {
            if (component is not T result || (type != null && !type.IsInstanceOfType(component)) ||
                !component.IsValid() || (tag != null && !component.ComponentHasTag(tag))) continue;
            if (matches == null) return result;
            matches.Add(result);
        }
        return null;
    }

    internal T? ReadComponent<T>(int slot, ulong key, ComponentFilter filter) where T : UActorComponent
    {
        if (filter.ManagedName is { } name)
            return QueryComponentScripts<T>(key, name, filter.Tag);
        var call = (delegate* unmanaged[Cdecl]<ulong, ushort, char*, int, ulong*, int>)Function(slot);
        ulong value;
        fixed (char* tag = filter.Tag)
        {
            AActor.Check(call(key, filter.Kind, tag, filter.Tag?.Length ?? 0, &value));
        }
        return value == 0 ? null : GetComponentProxy<T>(value);
    }
}
