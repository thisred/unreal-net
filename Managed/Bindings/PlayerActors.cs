namespace Orbit.Bindings;

/// <summary>A possessable UE Pawn. Direct [UClass] subclasses generate native Pawn classes.</summary>
public partial class APawn : AActor
{
    protected APawn() { }

    internal APawn(ActorWorld world, ActorId id) : base(world, id) { }
}

/// <summary>A UE Character with the engine's capsule, skeletal mesh and movement component.</summary>
public partial class ACharacter : APawn
{
    protected ACharacter() { }

    internal ACharacter(ActorWorld world, ActorId id) : base(world, id) { }
}

/// <summary>A UE player controller. Select a generated controller class in the GameMode to control a player.</summary>
public partial class APlayerController : AActor
{
    protected APlayerController() { }

    internal APlayerController(ActorWorld world, ActorId id) : base(world, id) { }
}
