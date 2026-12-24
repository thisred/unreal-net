using Orbit.Bindings;
using Orbit.Contracts;

namespace QueryLab;

[UClass]
public abstract partial class AQueryLabHeroBase : ACharacter
{
    [UProperty(0, BlueprintReadWrite = true)]
    public partial int ProbeVisits { get; set; }

    public override void BeginPlay() => PlayerProbes.Register(this, false);
    public override void OnReload() => PlayerProbes.Register(this, true);
    public override void Tick(float deltaSeconds) => PlayerProbes.Ticked(this);
}

[UClass(DefaultPawn = true)]
public sealed partial class AQueryLabHero : AQueryLabHeroBase
{
    public override void BeginPlay()
    {
        // Entry has no geometry. Build one floor for all three versions using the public SDK.
        var floor = World.SpawnTargetPoint(GetActorLocation() - new FVector(0, 0, 180));
        floor.SetActorEnableCollision(true);
        var box = floor.AddComponent<UBoxComponent>();
        box.SetBoxExtent(new FVector(2000, 2000, 25));
        box.SetCollisionObjectType(ECollisionChannel.ECC_WorldStatic);
        box.SetCollisionResponseToAllChannels(ECollisionResponse.ECR_Ignore);
        box.SetCollisionResponseToChannel(ECollisionChannel.ECC_Pawn, ECollisionResponse.ECR_Block);
        box.SetCollisionEnabled(ECollisionEnabled.QueryAndPhysics);
        base.BeginPlay();
    }
}

[UClass]
public abstract partial class AQueryLabPawnBase : APawn
{
    [UProperty(0, BlueprintReadWrite = true)]
    public partial int ProbeVisits { get; set; }

    [DefaultComponent]
    public USceneComponent ProbeMarker { get; private set; } = null!;

    [DefaultComponent(Parent = nameof(ProbeMarker))]
    public USpringArmComponent ProbeArm { get; private set; } = null!;

    public override void BeginPlay() => PlayerProbes.Register(this, false);
    public override void OnReload() => PlayerProbes.Register(this, true);
    public override void Tick(float deltaSeconds) => PlayerProbes.Ticked(this);
}

[UClass]
public sealed partial class AQueryLabPawn : AQueryLabPawnBase
{
    [DefaultComponent(Parent = nameof(ProbeArm))]
    public UCameraComponent ProbeCamera { get; private set; } = null!;

    [DefaultComponent(Parent = nameof(ProbeMarker))]
    public UPointLightComponent ProbeLight { get; private set; } = null!;
}

[UClass]
public abstract partial class AQueryLabControllerBase : APlayerController
{
    [UProperty(0, BlueprintReadWrite = true)]
    public partial int ProbeVisits { get; set; }

    public override void BeginPlay() => PlayerProbes.Register(this, false);
    public override void OnReload() => PlayerProbes.Register(this, true);
    public override void Tick(float deltaSeconds) => PlayerProbes.Ticked(this);
}

[UClass(DefaultPlayerController = true)]
public sealed partial class AQueryLabController : AQueryLabControllerBase
{
    private bool _bound;
    internal bool Drive;
    internal int MovementEvents;

    public override void Tick(float deltaSeconds)
    {
        base.Tick(deltaSeconds);
        // The local controller can start before Enhanced Input is ready. Leave this subscription
        // to script retirement, so both DLL unload checks cover controller-owned callbacks.
        if (!_bound)
            _bound = World.TryBindInputAction("IA_OrbitProbe", ETriggerEvent.Triggered, MovePlayer, out _);
    }

    private void MovePlayer(FInputActionValue value)
    {
        if (!Drive || value.Type != EInputActionValueType.Axis2D || value.Y != 0.75 || GetPawn() is not ACharacter hero)
            return;
        hero.AddMovementInput(new FVector(1, 0, 0), (float)value.Y);
        MovementEvents++;
    }
}

// Static fields are local to each game DLL. ProbeVisits is stored on the original UE objects.
internal static class PlayerProbes
{
    private static readonly List<(AActor Actor, bool Reload)> Scripts = [];
    private static readonly HashSet<ActorId> Ticks = [];

    internal static void Register(AActor actor, bool reload) => Scripts.Add((actor, reload));
    internal static void Ticked(AActor actor) => Ticks.Add(actor.Id);

    private static T GetScript<T>(bool reload) where T : AActor
    {
        var matches = Scripts.Where(item => item.Actor is T).ToArray();
        if (matches.Length != 1 || matches[0].Reload != reload ||
            !Ticks.Contains(matches[0].Actor.Id) ||
            matches[0].Actor.GetClassPath() != $"/Script/OrbitBridge.{typeof(T).Name[1..]}")
            throw new InvalidOperationException($"Expected one active {typeof(T).Name} with reload={reload} and a tick.");
        return (T)matches[0].Actor;
    }

    internal static async Task VerifyAsync(AQueryLabBeacon beacon)
    {
        var world = beacon.World;
        // The template advances 10 cm in V1 and 25 cm in V2, after these checks.
        int previous = beacon.DistanceMoved switch { 0 => 0, 10 => 1, 35 => 2, _ => throw new InvalidOperationException() };
        bool reload = previous != 0;
        if (!reload)
            world.SpawnActor<AQueryLabPawn>(new FVector(0, -10000, 2000));
        for (int i = 0; i < 24 && Ticks.Count < 3; ++i)
            await world.NextFrameAsync();

        var hero = GetScript<AQueryLabHero>(reload);
        var controller = GetScript<AQueryLabController>(reload);
        var other = GetScript<AQueryLabPawn>(reload);
        if (hero.ProbeVisits++ != previous || controller.ProbeVisits++ != previous || other.ProbeVisits++ != previous)
            throw new InvalidOperationException("Player state did not survive reload.");
        if (world.GetPlayerPawn() is not ACharacter player || player.Id != hero.Id ||
            world.GetPlayerController() is not { } local || local.Id != controller.Id ||
            world.FindActor(hero.Id) != player || world.FindActor(controller.Id) != local ||
            controller.GetPawn() != player || local.GetPawn() != player || !controller.IsLocalController() ||
            player.GetController() != local || !hero.IsLocallyControlled() || !hero.IsPlayerControlled())
            throw new InvalidOperationException("Expected a local controller possessing the generated character.");
        if (world.FindActor(other.Id) is not APawn pawn || pawn is ACharacter || other.IsPlayerControlled() ||
            pawn.GetRootComponent() is not { } root || other.ProbeMarker.GetAttachParent() != root)
            throw new InvalidOperationException("Expected a separate unpossessed pawn with a scene root.");
        // Restored scripts become visible only after all OnReload callbacks have returned.
        if (!ReferenceEquals(player.GetScript<AQueryLabHeroBase>(), hero) ||
            !ReferenceEquals(player.GetScript<AQueryLabHero>(), hero) ||
            !ReferenceEquals(local.GetScript<AQueryLabControllerBase>(), controller) ||
            !ReferenceEquals(local.GetScript<AQueryLabController>(), controller) ||
            !ReferenceEquals(pawn.GetScript<AQueryLabPawnBase>(), other) ||
            !ReferenceEquals(pawn.GetScript<AQueryLabPawn>(), other) ||
            player.GetScript<AQueryLabPawnBase>() != null)
            throw new InvalidOperationException("Expected base and derived lookups to resolve the same active player script.");
        USkeletalMeshComponent mesh = hero.GetMesh();
        UCapsuleComponent capsule = hero.GetCapsuleComponent();
        UCharacterMovementComponent movement = hero.GetCharacterMovement();
        if (capsule.Id == mesh.Id || capsule.GetOwner()?.Id != hero.Id ||
            mesh.GetOwner()?.Id != hero.Id || player.GetRootComponent() != capsule ||
            player.GetCapsuleComponent() != capsule || player.GetMesh() != mesh ||
            player.GetCharacterMovement() != movement || movement.GetOwner()?.Id != hero.Id ||
            hero.GetComponent<UCapsuleComponent>() != capsule ||
            hero.GetComponent<UCharacterMovementComponent>() != movement ||
            player.GetComponent<UMovementComponent>() != movement)
            throw new InvalidOperationException("Expected the original UE capsule, mesh and movement proxies.");
        WorldQueries.VerifyCapsule(capsule);
        if (other.ProbeArm.GetAttachParent() != other.ProbeMarker ||
            other.ProbeLight.GetAttachParent() != other.ProbeMarker ||
            pawn.GetComponent<ULightComponent>() != other.ProbeLight ||
            pawn.GetComponent<USpringArmComponent>() != other.ProbeArm)
            throw new InvalidOperationException("Default components did not retain their inherited types or attachments.");
        other.ProbeLight.SetIntensity(120);
        other.ProbeLight.SetAttenuationRadius(300);
        WorldQueries.VerifyProperties(other, movement, previous);

        float walk = hero.MaxWalkSpeed, jump = hero.JumpZVelocity;
        try
        {
            hero.MaxWalkSpeed = 425;
            hero.JumpZVelocity = 575;
            if (player.MaxWalkSpeed != 425 || player.JumpZVelocity != 575)
                throw new InvalidOperationException("Character movement settings did not round-trip.");
        }
        finally
        {
            hero.MaxWalkSpeed = walk;
            hero.JumpZVelocity = jump;
        }

        await WaitForGround(player);
        if (!player.CanJump() || !controller.Possess(player))
            throw new InvalidOperationException("Expected a grounded, possessed character.");
        double start = player.GetActorLocation().X;
        controller.Drive = true;
        for (int i = 0; i < 24 && (controller.MovementEvents == 0 || player.GetActorLocation().X <= start ||
            player.GetVelocity().X <= 0); ++i)
            await world.NextFrameAsync();
        controller.Drive = false;
        if (controller.MovementEvents == 0 || player.GetActorLocation().X <= start || player.GetVelocity().X <= 0)
            throw new InvalidOperationException($"Expected controller-driven character movement, events={controller.MovementEvents}.");
        movement.StopMovementImmediately();
        if (player.GetVelocity() != default)
            throw new InvalidOperationException("Expected StopMovementImmediately to zero the player's velocity.");
        double ground = player.GetActorLocation().Z;
        player.Jump();
        for (int i = 0; i < 12 && !player.IsFalling(); i++) await world.NextFrameAsync();
        player.StopJumping();
        if (!player.IsFalling() || player.GetActorLocation().Z <= ground)
            throw new InvalidOperationException("Expected UE character movement to lift the character off the floor.");
        await WaitForGround(player);
        try
        {
            world.SpawnActor<AQueryLabController>(default);
            throw new InvalidOperationException("Controller spawning must be owned by the game mode.");
        }
        catch (NotSupportedException) { }

        var rotation = local.GetControlRotation();
        local.SetControlRotation(new FRotator(0, 36, 0));
        if (player.GetControlRotation().Yaw != 36 || controller.GetControlRotation().Yaw != 36)
            throw new InvalidOperationException("Pawn and controller disagree on control rotation.");
        local.SetControlRotation(rotation);
        if (!local.UnPossess() || !local.UnPossess() || player.GetController() != null || local.GetPawn() != null ||
            !controller.Possess(pawn) || pawn.GetController() != local || world.GetPlayerPawn() != pawn ||
            !local.Possess(player) || pawn.GetController() != null || world.GetPlayerPawn() != player)
            throw new InvalidOperationException("Could not transfer control to a pawn and back to the original character.");
    }

    private static async Task WaitForGround(ACharacter player)
    {
        // The packaged test can run uncapped. Jump duration is measured in game seconds, not frames.
        double deadline = player.World.GameTimeSeconds + 3;
        while (!player.IsMovingOnGround() && player.World.GameTimeSeconds < deadline)
            await player.World.NextFrameAsync();
        if (!player.IsMovingOnGround() || player.IsFalling() ||
            player.World.GetPlayerPawn(out bool grounded) != player || !grounded)
            throw new InvalidOperationException($"Expected a landing, position={player.GetActorLocation()}.");
    }
}
