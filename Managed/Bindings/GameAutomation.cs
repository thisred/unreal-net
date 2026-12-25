namespace Orbit.Bindings;

public sealed unsafe partial class ActorWorld
{
    /// <summary>Check an Unreal command-line flag without the leading dash.</summary>
    public bool HasLaunchFlag(string flag)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(flag);
        if (flag.Length > 128 || flag.Any(c => !char.IsAsciiLetterOrDigit(c) && c != '_' && c != '-'))
            throw new ArgumentException("Expected a flag name.", nameof(flag));
        var check = (delegate* unmanaged[Cdecl]<uint, char*, int, byte*, int>)Function(HasLaunchFlagSlot);
        byte result;
        fixed (char* text = flag) AActor.Check(check(_mount, text, flag.Length, &result));
        return result != 0;
    }

    /// <summary>UE's absolute project Saved directory, including any launch-time user directory override.</summary>
    public string GetSavedDirectory()
    {
        var read = (delegate* unmanaged[Cdecl]<uint, char*, int, int>)Function(GetSavedDirectorySlot);
        const int capacity = 4096;
        char* buffer = stackalloc char[capacity];
        int length = read(_mount, buffer, capacity);
        if (length < 0) AActor.Check(length);
        if (length > capacity) throw new InvalidOperationException("Invalid UE directory length.");
        return new string(buffer, 0, length);
    }

    /// <summary>Capture the next rendered frame to Saved/path.png. Standalone games can opt into Slate and UMG
    /// with -UnrealNetCaptureUI. Returns false when unavailable or already queued.</summary>
    public bool RequestScreenshot(string path)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        if (path.Length > 1023 || path.Split('/').Any(part => part.Length == 0 ||
            part.Any(c => !char.IsAsciiLetterOrDigit(c) && c != '_' && c != '-')))
            throw new ArgumentException("Use a relative path without extension, e.g. Tests/Room-1.", nameof(path));
        var request = (delegate* unmanaged[Cdecl]<uint, char*, int, int>)Function(RequestGameScreenshotSlot);
        fixed (char* name = path) return PlayerAvailable(request(_mount, name, path.Length));
    }

    /// <summary>Request an orderly standalone game exit. Editor, PIE and dedicated server calls return false.</summary>
    public bool RequestGameExit(byte status = 0)
    {
        var exit = (delegate* unmanaged[Cdecl]<uint, byte, int>)Function(RequestGameExitSlot);
        return PlayerAvailable(exit(_mount, status));
    }
}

public unsafe partial class APlayerController
{
    /// <summary>Deliver a local button press or release directly to this UE controller.
    /// Returns false if its viewport is unavailable. Does not modify system input.</summary>
    public bool SendInputKey(string key, bool down)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(key);
        if (key.Length > 1023 || key.Contains('\0')) throw new ArgumentException("Expected a UE key name.", nameof(key));
        var send = (delegate* unmanaged[Cdecl]<ulong, char*, int, byte, int>)World.Function(ActorWorld.SendPlayerKeySlot);
        fixed (char* text = key)
        {
            int status = send(Id.Key, text, key.Length, down ? (byte)1 : (byte)0);
            if (status == 1) return false;
            if (status == -2) throw new ArgumentException($"Unknown UE key '{key}'.", nameof(key));
            Check(status);
            return true;
        }
    }
}
