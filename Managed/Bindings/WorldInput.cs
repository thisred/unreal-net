namespace Orbit.Bindings;

/// <summary>Raw UE key state for this frame. Reading a transition does not consume it.</summary>
public readonly record struct InputKeyState(bool IsDown, bool WasJustPressed, bool WasJustReleased, float AnalogValue);

public sealed unsafe partial class ActorWorld
{
    // Player input is polled on the game thread. A controller can be absent during startup or travel.
    private static bool PlayerAvailable(int status)
    {
        if (status == 1) return false;
        AActor.Check(status);
        return true;
    }

    /// <summary>Poll a registered UE key such as "E", "LeftMouseButton" or "MouseX".
    /// Returns default if the local controller is unavailable. Enhanced Input mappings aren't evaluated here.</summary>
    public InputKeyState GetInputKey(string key, int playerIndex = 0)
    {
        ArgumentOutOfRangeException.ThrowIfNegative(playerIndex);
        ArgumentException.ThrowIfNullOrWhiteSpace(key);
        if (key.Length > 1023 || key.Contains('\0'))
        {
            throw new ArgumentException("Expected a UE key name.", nameof(key));
        }
        var read = (delegate* unmanaged[Cdecl]<uint, int, char*, int, byte*, float*, int>)Function(ReadInputKeySlot);
        byte flags;
        float value;
        fixed (char* text = key)
        {
            int status = read(_mount, playerIndex, text, key.Length, &flags, &value);
            if (status == -2) throw new ArgumentException($"Unregistered UE key '{key}'.", nameof(key));
            if (!PlayerAvailable(status)) return default;
        }
        return new InputKeyState((flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0, value);
    }

    /// <summary>Read the local player's camera in world space. Uses the pawn's eyes before the first camera update.</summary>
    public bool TryGetPlayerViewPoint(out FVector location, out FRotator rotation, int playerIndex = 0)
    {
        ArgumentOutOfRangeException.ThrowIfNegative(playerIndex);
        var read = (delegate* unmanaged[Cdecl]<uint, int, FVector*, FRotator*, int>)Function(ReadPlayerViewSlot);
        FVector eye = default;
        FRotator aim = default;
        bool available = PlayerAvailable(read(_mount, playerIndex, &eye, &aim));
        location = eye;
        rotation = aim;
        return available;
    }

    /// <summary>Borrow the local player's currently possessed pawn, or null before possession.</summary>
    public APawn? GetPlayerPawn(int playerIndex = 0) => GetPlayerPawn(out _, playerIndex);

    /// <summary>Also query IsMovingOnGround on the pawn's movement component if present.</summary>
    public APawn? GetPlayerPawn(out bool grounded, int playerIndex = 0)
    {
        ArgumentOutOfRangeException.ThrowIfNegative(playerIndex);
        var read = (delegate* unmanaged[Cdecl]<uint, int, ulong*, byte*, int>)Function(GetPlayerPawnSlot);
        ulong key;
        byte onGround;
        if (!PlayerAvailable(read(_mount, playerIndex, &key, &onGround)))
        {
            grounded = false;
            return null;
        }
        if (key == 0 || key >> 32 != _mount)
        {
            throw new InvalidOperationException("UE returned a pawn outside the current world.");
        }
        grounded = onGround != 0;
        return (APawn)_actors.Get(this, new ActorId(key));
    }

    /// <summary>Submit world-space input to the local pawn. Returns false if the pawn is unavailable.</summary>
    public bool AddMovementInput(FVector direction, float scale = 1, int playerIndex = 0)
    {
        ArgumentOutOfRangeException.ThrowIfNegative(playerIndex);
        direction.Validate();
        if (!float.IsFinite(scale)) throw new ArgumentOutOfRangeException(nameof(scale));
        var move = (delegate* unmanaged[Cdecl]<uint, int, FVector*, float, int>)Function(AddMovementInputSlot);
        return PlayerAvailable(move(_mount, playerIndex, &direction, scale));
    }

    /// <summary>Submit yaw and pitch deltas to the local controller. Returns false if it is unavailable.</summary>
    public bool AddLookInput(float yaw, float pitch, int playerIndex = 0)
    {
        ArgumentOutOfRangeException.ThrowIfNegative(playerIndex);
        if (!float.IsFinite(yaw)) throw new ArgumentOutOfRangeException(nameof(yaw));
        if (!float.IsFinite(pitch)) throw new ArgumentOutOfRangeException(nameof(pitch));
        var look = (delegate* unmanaged[Cdecl]<uint, int, float, float, int>)Function(AddLookInputSlot);
        return PlayerAvailable(look(_mount, playerIndex, yaw, pitch));
    }
}
