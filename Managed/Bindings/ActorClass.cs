namespace Orbit.Bindings;

/// <summary>Expose a TSubclassOf&lt;AActor&gt; selection on a generated UE class. An empty selection or
/// a class incompatible with the optional managed [UClass] constraint binds as null.</summary>
[AttributeUsage(AttributeTargets.Property, Inherited = false)]
public sealed class ActorClassPropertyAttribute(Type? baseType = null) : Attribute
{
    public Type? BaseType { get; } = baseType;
}

/// <summary>An Actor class held by UE until the current world binding disconnects.</summary>
public sealed class ActorClass
{
    internal ActorWorld World { get; }
    internal ulong Key { get; }
    public string Path { get; }

    internal ActorClass(ActorWorld world, ulong key, string path)
    {
        World = world;
        Key = key;
        Path = path;
    }
}

public sealed unsafe partial class ActorWorld
{
    internal ActorClass? ReadActorClassProperty(ulong owner, string name, string baseType)
    {
        var read = (delegate* unmanaged[Cdecl]<ulong, char*, int, char*, int, ulong*, char*, int, int>)
            Function(ReadActorClassPropertySlot);
        const int capacity = 2048;
        char* path = stackalloc char[capacity];
        ulong key;
        int length;
        fixed (char* field = name, required = baseType)
            length = read(owner, field, name.Length, required, baseType.Length, &key, path, capacity);
        if (length < 0) AActor.Check(length);
        if (length == 0 && key == 0) return null;
        if (length <= 0 || length > capacity || key >> 32 != _mount)
            throw new InvalidOperationException($"Invalid actor class returned for {name}.");
        if (!_classes.TryGetValue(key, out var type))
        {
            type = new ActorClass(this, key, new string(path, 0, length));
            _classes.Add(key, type);
        }
        return type;
    }
}
