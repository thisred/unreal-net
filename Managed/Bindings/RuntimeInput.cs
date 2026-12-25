using System.Runtime.InteropServices;
using System.Text;

namespace Orbit.Bindings;

/// <summary>Map one UE key. Swizzle moves a scalar X input to the Y axis.</summary>
public readonly record struct InputKeyMapping(string Key, bool Negate = false, bool Swizzle = false);

/// <summary>Optional same-frame engine handling. Move uses the pawn's forward and right vectors.</summary>
public enum InputForward : byte { None, Move, Look, Quit }

public sealed unsafe partial class ActorWorld
{
    [StructLayout(LayoutKind.Sequential)]
    private readonly record struct MappedKey(int Offset, int Length, int Modifiers);

    /// <summary>Create a transient Enhanced Input action and context for one local player.
    /// BindInputAction can also subscribe by short name. Dispose on the game thread to remove the context.</summary>
    public IDisposable AddRuntimeInputMapping(string name, EInputActionValueType type, ReadOnlySpan<InputKeyMapping> keys,
        InputForward forward = InputForward.None, float scale = 1, bool cumulative = false, int priority = 0, int playerIndex = 0)
    {
        var owner = InputOwner(name, playerIndex);
        if (!Enum.IsDefined(type)) throw new ArgumentOutOfRangeException(nameof(type));
        if (!Enum.IsDefined(forward)) throw new ArgumentOutOfRangeException(nameof(forward));
        if (keys.Length is < 1 or > 64) throw new ArgumentOutOfRangeException(nameof(keys));
        if (!float.IsFinite(scale)) throw new ArgumentOutOfRangeException(nameof(scale));
        if (forward is InputForward.Move or InputForward.Look && type != EInputActionValueType.Axis2D)
            throw new ArgumentException("Move and Look require an Axis2D action.", nameof(type));
        if (forward == InputForward.Quit && type != EInputActionValueType.Boolean)
            throw new ArgumentException("Quit requires a Boolean action.", nameof(type));
        var text = new StringBuilder(name);
        var data = stackalloc MappedKey[keys.Length];
        for (int i = 0; i < keys.Length; i++)
        {
            var key = keys[i];
            if (string.IsNullOrWhiteSpace(key.Key) || key.Key.Length > 1023 || key.Key.Contains('\0'))
                throw new ArgumentException("Expected a UE key name.", nameof(keys));
            data[i] = new(text.Length, key.Key.Length, (key.Negate ? 1 : 0) | (key.Swizzle ? 2 : 0));
            text.Append(key.Key);
        }
        var add = (delegate* unmanaged[Cdecl]<uint, int, char*, int, int, MappedKey*, int, int, byte, byte, byte, float, ulong, int>)
            Function(AddRuntimeInputMappingSlot);
        ulong token = checked(++_lastInput);
        fixed (char* names = text.ToString())
        {
            int status = add(_mount, playerIndex, names, text.Length, name.Length, data, keys.Length, priority,
                (byte)type, (byte)forward, cumulative ? (byte)1 : (byte)0, scale, token);
            if (status == 2) throw new ArgumentException($"Unknown UE key in action '{name}'.", nameof(keys));
            CheckInput(status, name, playerIndex);
        }
        return TrackInput(token, owner, null);
    }
}

public unsafe partial class APlayerController
{
    /// <summary>Give the game viewport input focus and set mouse cursor visibility.</summary>
    public void SetInputModeGameOnly(bool showMouseCursor = false) => ControllerInput(0, showMouseCursor);

    /// <summary>Let UMG handle input first and route unhandled input to the game.</summary>
    public void SetInputModeGameAndUI(bool showMouseCursor = true) => ControllerInput(3, showMouseCursor);

    /// <summary>UE stacks these requests. Balance each true with one false.</summary>
    public void SetIgnoreMoveInput(bool ignore) => ControllerInput(1, ignore);

    /// <summary>UE stacks these requests. Balance each true with one false.</summary>
    public void SetIgnoreLookInput(bool ignore) => ControllerInput(2, ignore);

    private void ControllerInput(byte mode, bool value)
    {
        var set = (delegate* unmanaged[Cdecl]<ulong, byte, byte, int>)World.Function(ActorWorld.SetControllerInputSlot);
        Check(set(Id.Key, mode, value ? (byte)1 : (byte)0));
    }
}
