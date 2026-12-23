namespace Orbit.Bindings;

/// <summary>A Blueprint class held by UE until the current world binding disconnects.</summary>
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
