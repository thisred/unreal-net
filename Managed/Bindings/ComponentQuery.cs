namespace Orbit.Bindings;

/// <summary>A component class in the generated UE type table. The default value is invalid.</summary>
public readonly struct TSubclassOf<T> where T : UActorComponent
{
    private readonly ushort _kind;

    private TSubclassOf(ushort kind)
    {
        _kind = kind;
    }

    public static TSubclassOf<T> Of<TDerived>() where TDerived : T
    {
        return new TSubclassOf<T>(ComponentTypes.Kind<TDerived>());
    }

    internal ushort Kind
    {
        get
        {
            return _kind != 0 ? _kind : throw new ArgumentException("Specify a registered component class with Of<TDerived>().");
        }
    }
}

internal readonly struct ComponentFilter
{
    internal ushort Kind { get; }
    internal string? Tag { get; }

    internal ComponentFilter(TSubclassOf<UActorComponent> componentClass)
    {
        Kind = componentClass.Kind;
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

public sealed unsafe partial class ActorWorld
{
    internal T? ReadComponent<T>(int slot, ulong key, ComponentFilter filter) where T : UActorComponent
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, ushort, char*, int, ulong*, int>)Function(slot);
        ulong value;
        fixed (char* tag = filter.Tag)
        {
            AActor.Check(call(key, filter.Kind, tag, filter.Tag?.Length ?? 0, &value));
        }
        return value == 0 ? null : GetComponentProxy<T>(value);
    }
}
