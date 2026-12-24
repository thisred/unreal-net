using System.Buffers.Binary;

namespace Orbit.Bindings;

/// <summary>A managed implementation of a reflected UE interface. Read the property again after a script reload.</summary>
public readonly struct TScriptInterface<T> where T : class
{
    private readonly T? _target;

    public TScriptInterface(T? value)
    {
        if (!typeof(T).IsInterface || value is not (null or AActor or UActorComponent or UObject))
            throw new ArgumentException("Expected an interface implemented by a managed UE instance.", nameof(value));
        _target = value;
    }

    public bool IsNull => _target == null;

    /// <summary>Returns the bound implementation while its object and gameplay generation remain valid.</summary>
    public T? Get() => _target switch
    {
        AActor { Access.IsCurrent: true } actor when actor.IsValid() => _target,
        UActorComponent { Access.IsCurrent: true } component when component.IsValid() => _target,
        UObject { Access.IsCurrent: true } instance when instance.IsValid() => _target,
        _ => null
    };
}

public abstract partial class ActorBehavior
{
    protected TScriptInterface<T> ReadInterface<T>(string name) where T : class => new ScriptValue(Native, name).ReadInterface<T>();
    protected void WriteInterface<T>(string name, TScriptInterface<T> value) where T : class => new ScriptValue(Native, name).WriteInterface(value);
}

public abstract partial class UObject
{
    protected TScriptInterface<T> ReadInterface<T>(string name) where T : class => new ScriptValue(Native, name).ReadInterface<T>();
    protected void WriteInterface<T>(string name, TScriptInterface<T> value) where T : class => new ScriptValue(Native, name).WriteInterface(value);
}

public readonly unsafe partial struct ScriptValue
{
    private const int InterfaceSize = 1 + sizeof(ulong);

    public TScriptInterface<T> ReadInterface<T>() where T : class
    {
        byte* data = stackalloc byte[InterfaceSize];
        ReadExact(ScriptValueKind.Interface, data, InterfaceSize);
        ulong key = BinaryPrimitives.ReadUInt64LittleEndian(new ReadOnlySpan<byte>(data + 1, sizeof(ulong)));
        if (data[0] == 0 && key == 0) return default;
        if (key == 0) throw new InvalidDataException("Expected a non-null interface key.");
        object? target = data[0] switch
        {
            1 => _access.ResolveActor<AActor>(key),
            2 => _access.ResolveComponent<UActorComponent>(key),
            3 => _access.ResolveObject(key),
            _ => throw new InvalidDataException("Invalid UE interface target kind.")
        };
        if (target is not T implementation)
            throw new InvalidOperationException($"No current managed implementation of {typeof(T).FullName} for {Name}.");
        return new TScriptInterface<T>(implementation);
    }

    public void WriteInterface<T>(TScriptInterface<T> value) where T : class
    {
        // Each of the three registries owns a separate key space. Check ownership before crossing into UE.
        (byte kind, ulong key) = value.Get() switch
        {
            AActor actor => ((byte)1, _access.GetActorKey(actor)),
            UActorComponent component => ((byte)2, _access.GetComponentKey(component)),
            UObject instance => ((byte)3, _access.GetObjectKey(instance)),
            null when value.IsNull => ((byte)0, 0UL),
            _ => throw new ObjectDisposedException(nameof(value), "The interface target is unbound or no longer valid.")
        };
        byte* data = stackalloc byte[InterfaceSize];
        data[0] = kind;
        BinaryPrimitives.WriteUInt64LittleEndian(new Span<byte>(data + 1, sizeof(ulong)), key);
        WriteBuffer(ScriptValueKind.Interface, data, InterfaceSize);
    }
}
