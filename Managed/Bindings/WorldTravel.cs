namespace Orbit.Bindings;

public sealed unsafe partial class ActorWorld
{
    /// <summary>The full package name of the current map, without the editor's PIE prefix.</summary>
    public string MapPackageName
    {
        get
        {
            var read = (delegate* unmanaged[Cdecl]<uint, char*, int, int>)Function(ReadMapPackageNameSlot);
            const int capacity = 1024;
            char* buffer = stackalloc char[capacity];
            int length = read(_mount, buffer, capacity);
            if (length < 0) AActor.Check(length);
            if (length is 0 or > capacity) throw new InvalidOperationException("Invalid UE map package name.");
            return new string(buffer, 0, length);
        }
    }

    // Host only. The installer must verify the entire group before passing its immutable local path.
    internal void MountIoStoreChunk(string pakPath)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(pakPath);
        if (pakPath.Length > 4096 || pakPath.Contains('\0') || !Path.IsPathFullyQualified(pakPath) ||
            !pakPath.EndsWith(".pak", StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException("Expected a local absolute .pak path.", nameof(pakPath));
        var mount = (delegate* unmanaged[Cdecl]<uint, char*, int, int>)Function(MountIoStoreChunkSlot);
        int result;
        fixed (char* path = pakPath) result = mount(_mount, path, pakPath.Length);
        if (result == -3) throw new NotSupportedException("Mounting requires a cooked game with Pak support.");
        if (result == -4) throw new FileNotFoundException("Missing .pak, .utoc or .ucas chunk file.", pakPath);
        if (result == -5) throw new IOException($"UE failed to mount '{pakPath}'.");
        AActor.Check(result);
    }

    /// <summary>Queue local map travel. The next world starts after this callback returns.
    /// Optional gameMode is a native class path such as /Script/OrbitBridge.OrbitPlayerGameMode.</summary>
    public void OpenLevel(string mapPackageName, string? gameMode = null)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(mapPackageName);
        if (mapPackageName.Length > 1023 || mapPackageName.Contains('\0'))
            throw new ArgumentException("Expected a map package name.", nameof(mapPackageName));
        if (gameMode != null && (gameMode.Length > 1023 || !gameMode.StartsWith("/Script/", StringComparison.Ordinal) ||
            gameMode.AsSpan(8).ContainsAnyExcept("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.")))
            throw new ArgumentException("Expected a native game mode class path.", nameof(gameMode));
        var open = (delegate* unmanaged[Cdecl]<uint, char*, int, char*, int, int>)Function(OpenGameLevelSlot);
        int result;
        fixed (char* map = mapPackageName)
        fixed (char* mode = gameMode)
            result = open(_mount, map, mapPackageName.Length, mode, gameMode?.Length ?? 0);
        if (result == -2) throw new ArgumentException("Expected a /Game/ or /Engine/ map package.", nameof(mapPackageName));
        if (result == -4) throw new FileNotFoundException($"UE could not find map package '{mapPackageName}'.");
        if (result == -5) throw new TypeLoadException($"UE could not resolve game mode '{gameMode}'.");
        AActor.Check(result);
    }
}
