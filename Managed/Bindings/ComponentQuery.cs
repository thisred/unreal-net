namespace Orbit.Bindings;

/// <summary>A UE class constrained to T. The default is null and cannot be used as a component filter.</summary>
public readonly struct TSubclassOf<T> : IEquatable<TSubclassOf<T>>, IScriptPath<TSubclassOf<T>> where T : class
{
    static ScriptValueKind IScriptPath<TSubclassOf<T>>.Kind => ScriptValueKind.Class;

    // Preserve native component kinds and existing negative managed ids in unmanaged actor state.
    // Full UE paths also use the name table. A path never identifies a managed component filter.
    private readonly int _kind;
    internal string? ManagedName => _kind < 0 && ComponentNames.Get(_kind) is { } name && name[0] != '/' ? name : null;

    public bool IsNull => _kind == 0;
    public string Path
    {
        get
        {
            if (_kind == 0) return "";
            if (_kind > 0) return ComponentTypes.ClassPaths[_kind - 1];
            string name = ComponentNames.Get(_kind);
            return name[0] == '/' ? name : "managed:" + name;
        }
    }

    private TSubclassOf(int kind)
    {
        _kind = kind;
    }

    public static TSubclassOf<T> Of<TDerived>() where TDerived : T
    {
        var type = typeof(TDerived);
        if (type.Assembly == typeof(UActorComponent).Assembly)
        {
            if (type.IsAssignableTo(typeof(UActorComponent))) return new(ComponentTypes.Kind<TDerived>());
            if (type == typeof(UObject)) return FromPath("/Script/CoreUObject.Object");
            if (type == typeof(AActor) || type == typeof(APawn) || type == typeof(ACharacter) || type == typeof(APlayerController))
                return FromPath("/Script/Engine." + type.Name[1..]);
            throw new NotSupportedException($"No UE class selector is registered for {type}.");
        }
        if (type.IsGenericType || type.FullName is not { Length: > 0 and < 1024 } name ||
            !type.IsAssignableTo(typeof(UActorComponent)) && !type.IsAssignableTo(typeof(AActor)) && !type.IsAssignableTo(typeof(UObject)))
            throw new ArgumentException("Expected a generated UE class.");
        return new TSubclassOf<T>(ComponentNames.Register(name));
    }

    /// <summary>Reference an already loaded class by its UE object path. UE validates the base class on transfer.</summary>
    public static TSubclassOf<T> FromPath(string path)
    {
        StructText.Validate(path);
        if (path.Length == 0) return default;
        int dot = path.IndexOf('.');
        bool script = path.StartsWith("/Script/", StringComparison.Ordinal);
        if (dot <= (script ? 8 : 6) || dot >= 1024 || path.Length - dot - 1 is 0 or >= 1024 ||
            path.LastIndexOf('.') != dot || path.Contains(':') || path.Contains('\\') || path.Contains("//", StringComparison.Ordinal) ||
            path[dot - 1] == '/' || path.AsSpan(dot + 1).Contains('/') || path.Any(char.IsWhiteSpace) ||
            !script && (!(path.StartsWith("/Game/", StringComparison.Ordinal) ||
                path.StartsWith("/Engine/Transient.UnrealNet_", StringComparison.Ordinal)) || !path.EndsWith("_C", StringComparison.Ordinal)))
            throw new ArgumentException("Expected a UE class path such as /Script/Engine.Actor or /Game/BP_Item.BP_Item_C.", nameof(path));
        if (script && typeof(T).IsAssignableTo(typeof(UActorComponent)))
        {
            int index = Array.IndexOf(ComponentTypes.ClassPaths, path);
            if (index >= 0) return new(index + 1);
        }
        return new(ComponentNames.Register(path));
    }

    public override string ToString() => Path;
    public bool Equals(TSubclassOf<T> other) => _kind == other._kind;
    public override bool Equals(object? obj) => obj is TSubclassOf<T> other && Equals(other);
    public override int GetHashCode() => _kind;
    public static bool operator ==(TSubclassOf<T> left, TSubclassOf<T> right) => left.Equals(right);
    public static bool operator !=(TSubclassOf<T> left, TSubclassOf<T> right) => !left.Equals(right);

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
