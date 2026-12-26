namespace Orbit.Bindings;

public sealed unsafe partial class ActorWorld
{
    // Proxies live in Orbit.Bindings. Only the script attached to a UE instance belongs to the hot-reload DLL.
    private static AActor CreateActorProxy(ActorWorld world, ActorId id)
        => world.ReadValue<byte>(PlayerActorKindSlot, id.Key) switch
        {
            0 => new AActor(world, id),
            1 => new APawn(world, id),
            2 => new ACharacter(world, id),
            3 => new APlayerController(world, id),
            _ => throw new InvalidOperationException("UE returned an unknown actor kind.")
        };

    /// <summary>Borrow a local player controller even when it has no pawn.</summary>
    public APlayerController? GetPlayerController(int playerIndex = 0)
    {
        ArgumentOutOfRangeException.ThrowIfNegative(playerIndex);
        var read = (delegate* unmanaged[Cdecl]<uint, int, ulong*, int>)Function(ReadLocalControllerSlot);
        ulong key;
        if (!PlayerAvailable(read(_mount, playerIndex, &key))) return null;
        return (APlayerController?)BorrowedActor(key);
    }

    internal AActor? PossessionPeer(ActorId id) => BorrowedActor(ReadValue<ulong>(ReadPossessionSlot, id.Key));

    internal void AddActorLook(ActorId id, float yaw, float pitch)
    {
        if (!float.IsFinite(yaw)) throw new ArgumentOutOfRangeException(nameof(yaw));
        if (!float.IsFinite(pitch)) throw new ArgumentOutOfRangeException(nameof(pitch));
        var call = (delegate* unmanaged[Cdecl]<ulong, float, float, int>)Function(AddActorLookInputSlot);
        AActor.Check(call(id.Key, yaw, pitch));
    }
}

public unsafe partial class APawn
{
    /// <summary>The current controller, including AI controllers. An unpossessed pawn returns null.</summary>
    public AActor? GetController() => World.PossessionPeer(Id);

    /// <summary>Null when unpossessed. Like As, a mismatched UE class is an error.</summary>
    public T? GetController<T>() where T : BlueprintProxy, INativeView<T, AActor> => GetController()?.As<T>();

    public bool IsLocallyControlled() => (World.ReadValue<byte>(ActorWorld.ReadPawnControlSlot, Id.Key) & 1) != 0;
    public bool IsPlayerControlled() => (World.ReadValue<byte>(ActorWorld.ReadPawnControlSlot, Id.Key) & 2) != 0;
    public FRotator GetControlRotation() => World.ReadValue<FRotator>(ActorWorld.ReadControlRotationSlot, Id.Key);

    /// <summary>Send movement to this pawn. A bare APawn needs a movement component or its own movement logic.</summary>
    public void AddMovementInput(FVector worldDirection, float scale = 1, bool force = false)
    {
        worldDirection.Validate();
        if (!float.IsFinite(scale)) throw new ArgumentOutOfRangeException(nameof(scale));
        var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, float, byte, int>)World.Function(ActorWorld.AddPawnMovementInputSlot);
        Check(call(Id.Key, &worldDirection, scale, force ? (byte)1 : (byte)0));
    }

    public void AddControllerYawInput(float value) => World.AddActorLook(Id, value, 0);
    public void AddControllerPitchInput(float value) => World.AddActorLook(Id, 0, value);
}

public unsafe partial class APlayerController
{
    public APawn? GetPawn() => (APawn?)World.PossessionPeer(Id);
    public bool IsLocalController() => World.ReadValue<byte>(ActorWorld.ReadPawnControlSlot, Id.Key) != 0;

    /// <summary>Queue absolute travel to a game server from a local standalone or client player.
    /// Returning from this call does not imply that the server accepted the connection.</summary>
    public void ConnectToServer(System.Net.IPEndPoint endpoint)
    {
        ArgumentNullException.ThrowIfNull(endpoint);
        var port = endpoint.Port;
        var address = endpoint.Address;
        if (port == 0 || address.Equals(System.Net.IPAddress.Any) || address.Equals(System.Net.IPAddress.IPv6Any) ||
            (address.AddressFamily == System.Net.Sockets.AddressFamily.InterNetworkV6 && address.ScopeId != 0))
            throw new ArgumentException("Expected an unscoped, non-wildcard IP address and a nonzero port.", nameof(endpoint));
        byte* bytes = stackalloc byte[16];
        if (!address.TryWriteBytes(new Span<byte>(bytes, 16), out int size))
            throw new ArgumentException("Expected an IPv4 or IPv6 address.", nameof(endpoint));
        var connect = (delegate* unmanaged[Cdecl]<ulong, byte*, int, int, int>)World.Function(ActorWorld.ConnectToServerSlot);
        var result = connect(Id.Key, bytes, size, port);
        if (result == -3) throw new InvalidOperationException("Only a local standalone or client player can connect to a server.");
        Check(result);
    }

    public void AddYawInput(float value) => World.AddActorLook(Id, value, 0);
    public void AddPitchInput(float value) => World.AddActorLook(Id, 0, value);
    public FRotator GetControlRotation() => World.ReadValue<FRotator>(ActorWorld.ReadControlRotationSlot, Id.Key);

    public void SetControlRotation(FRotator rotation)
    {
        rotation.Validate();
        var call = (delegate* unmanaged[Cdecl]<ulong, FRotator*, int>)World.Function(ActorWorld.WriteControlRotationSlot);
        Check(call(Id.Key, &rotation));
    }

    /// <summary>On the authority, ask UE to possess a pawn and check the result after possession callbacks.</summary>
    public bool Possess(APawn pawn)
    {
        ArgumentNullException.ThrowIfNull(pawn);
        if (!ReferenceEquals(pawn.World, World)) throw new ArgumentException("Pawn belongs to another world.", nameof(pawn));
        return ChangePossession(pawn.Id.Key);
    }

    public bool UnPossess() => ChangePossession(0);

    private bool ChangePossession(ulong key)
    {
        var change = (delegate* unmanaged[Cdecl]<ulong, ulong, byte*, int>)World.Function(ActorWorld.ChangePossessionSlot);
        byte changed;
        int result = change(Id.Key, key, &changed);
        if (result == -3) throw new InvalidOperationException("Changing possession requires authority.");
        Check(result);
        return changed != 0;
    }
}

public unsafe partial class ACharacter
{
    // The generator uses the most specific available return types for these three accessors.
    private T Body<T>(byte part) where T : UActorComponent
    {
        var read = (delegate* unmanaged[Cdecl]<ulong, byte, ulong*, int>)World.Function(ActorWorld.CharacterBodySlot);
        ulong key;
        Check(read(Id.Key, part, &key));
        if (key == 0) throw new InvalidOperationException("This character lacks the requested built-in component.");
        return World.GetComponentProxy<T>(key);
    }

    public bool CanJump() => World.ReadValue<byte>(ActorWorld.CharacterCanJumpSlot, Id.Key) != 0;
    public void Jump() => RequestJump(1);
    public void StopJumping() => RequestJump(0);

    private void RequestJump(byte pressed)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, byte, int>)World.Function(ActorWorld.CharacterJumpSlot);
        Check(call(Id.Key, pressed));
    }

    public void LaunchCharacter(FVector velocity, bool overrideXY = false, bool overrideZ = false)
    {
        velocity.Validate();
        var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, byte, byte, int>)World.Function(ActorWorld.CharacterLaunchSlot);
        Check(call(Id.Key, &velocity, overrideXY ? (byte)1 : (byte)0, overrideZ ? (byte)1 : (byte)0));
    }

    public bool IsMovingOnGround() => (World.ReadValue<byte>(ActorWorld.ReadCharacterMovementStateSlot, Id.Key) & 1) != 0;
    public bool IsFalling() => (World.ReadValue<byte>(ActorWorld.ReadCharacterMovementStateSlot, Id.Key) & 2) != 0;

    /// <summary>Maximum walking speed in centimeters per second.</summary>
    public float MaxWalkSpeed
    {
        get => Speed(ActorWorld.CharacterMaxWalkSpeedSlot);
        set => Speed(ActorWorld.CharacterMaxWalkSpeedSlot, value);
    }

    /// <summary>Initial upward jump speed in centimeters per second.</summary>
    public float JumpZVelocity
    {
        get => Speed(ActorWorld.CharacterJumpZVelocitySlot);
        set => Speed(ActorWorld.CharacterJumpZVelocitySlot, value);
    }

    private float Speed(int slot, float? update = null)
    {
        float value = update.GetValueOrDefault();
        if (!float.IsFinite(value) || value < 0) throw new ArgumentOutOfRangeException(nameof(update));
        var call = (delegate* unmanaged[Cdecl]<ulong, byte, float*, int>)World.Function(slot, recoverySafe: !update.HasValue);
        Check(call(Id.Key, update.HasValue ? (byte)1 : (byte)0, &value));
        return value;
    }
}
