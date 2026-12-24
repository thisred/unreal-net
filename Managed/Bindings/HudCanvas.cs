using System.Runtime.InteropServices;

namespace Orbit.Bindings;

/// <summary>Reusable overlay commands in local player canvas pixels. Submit copies a complete frame to UE.</summary>
public sealed class HudCanvas
{
    private const int CommandLimit = 2048;
    private const int TextLimit = 65536;

    [StructLayout(LayoutKind.Sequential)]
    private readonly record struct Command(float X, float Y, float Width, float Height, FLinearColor Color,
        int Offset = 0, int Length = 0, int Flags = 0);

    private Command[] _commands = new Command[64];
    private char[] _text = new char[512];
    private int _count;
    private int _length;

    /// <summary>Begin a new frame without discarding the allocated buffers.</summary>
    public void Clear() => _count = _length = 0;

    private void Prepare(float x, float y, FLinearColor color)
    {
        if (!float.IsFinite(x)) throw new ArgumentOutOfRangeException(nameof(x));
        if (!float.IsFinite(y)) throw new ArgumentOutOfRangeException(nameof(y));
        color.Validate();
        if (_count == CommandLimit) throw new InvalidOperationException("Too many HUD commands in one frame.");
        if (_count == _commands.Length) Array.Resize(ref _commands, _count * 2);
    }

    public void DrawRect(float x, float y, float width, float height, FLinearColor color)
    {
        if (!float.IsFinite(width) || width < 0) throw new ArgumentOutOfRangeException(nameof(width));
        if (!float.IsFinite(height) || height < 0) throw new ArgumentOutOfRangeException(nameof(height));
        if (width == 0 || height == 0) return;
        Prepare(x, y, color);
        _commands[_count++] = new(x, y, width, height, color);
    }

    /// <summary>Draw text with the engine's default UI font. Centering is relative to the supplied position.</summary>
    public void DrawText(ReadOnlySpan<char> text, float x, float y, float points, FLinearColor color,
        bool centerX = false, bool bold = false, bool centerY = false)
    {
        if (!float.IsFinite(points) || points <= 0 || points > 512) throw new ArgumentOutOfRangeException(nameof(points));
        if (text.IsEmpty) return;
        if (text.Length > TextLimit - _length || text.Contains('\0')) throw new ArgumentException("Invalid or excessive HUD text.", nameof(text));
        Prepare(x, y, color);
        if (_length + text.Length > _text.Length) Array.Resize(ref _text, Math.Max(_text.Length * 2, _length + text.Length));
        text.CopyTo(_text.AsSpan(_length));
        int flags = (centerX ? 1 : 0) | (bold ? 2 : 0) | (centerY ? 4 : 0);
        _commands[_count++] = new(x, y, points, 0, color, _length, text.Length, flags);
        _length += text.Length;
    }

    internal static unsafe bool Submit(APlayerController player, HudCanvas? frame)
    {
        var call = (delegate* unmanaged[Cdecl]<ulong, Command*, int, char*, int, int>)player.World.Function(ActorWorld.SubmitHudSlot);
        fixed (Command* data = frame?._commands)
        fixed (char* text = frame?._text)
        {
            int status = call(player.Id.Key, data, frame?._count ?? 0, text, frame?._length ?? 0);
            if (status == 1) return false;
            AActor.Check(status);
            return true;
        }
    }
}

public unsafe partial class APlayerController
{
    /// <summary>Returns false until this player's OrbitHUD has rendered its first frame.</summary>
    public bool TryGetHudSize(out int width, out int height)
    {
        var read = (delegate* unmanaged[Cdecl]<ulong, int*, int*, int>)World.Function(ActorWorld.ReadHudSizeSlot);
        int w = 0, h = 0;
        int status = read(Id.Key, &w, &h);
        if (status != 1) Check(status);
        width = w;
        height = h;
        return w > 0 && h > 0;
    }

    /// <summary>Replace the displayed frame. Returns false if no local OrbitHUD is available.</summary>
    public bool SubmitHud(HudCanvas canvas) => HudCanvas.Submit(this, canvas ?? throw new ArgumentNullException(nameof(canvas)));

    /// <summary>Remove all commands submitted to this player's HUD.</summary>
    public bool ClearHud() => HudCanvas.Submit(this, null);
}
