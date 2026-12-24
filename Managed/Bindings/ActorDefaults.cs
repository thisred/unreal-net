namespace Orbit.Bindings;

/// <summary>The earliest tick group requested for both the actor and its managed script component.</summary>
public enum ScriptTickGroup
{
    Inherit,
    PrePhysics,
    DuringPhysics,
    PostPhysics,
    PostUpdateWork
}

/// <summary>Native constructor defaults for a generated actor. Rebuild the class after changing these settings.</summary>
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class ActorDefaultsAttribute : Attribute
{
    /// <summary>Actor tags available before BeginPlay, including on instances of derived Blueprints.</summary>
    public string[] Tags { get; set; } = [];

    /// <summary>Name of the generated scene root on a plain AActor or AActor&lt;TState&gt;.</summary>
    public string? RootName { get; set; }

    /// <summary>Inherit leaves the engine defaults of the actor and script component unchanged.</summary>
    public ScriptTickGroup TickGroup { get; set; }
}
