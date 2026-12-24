namespace Orbit.Bindings;

/// <summary>A UE object path. Reading or writing a soft reference does not load or retain the asset.</summary>
public readonly record struct TSoftObjectPtr<T> : IScriptPath<TSoftObjectPtr<T>> where T : class
{
    private readonly SoftPath _path;
    private TSoftObjectPtr(string path) => _path = new SoftPath(path, isClass: false);
    static ScriptValueKind IScriptPath<TSoftObjectPtr<T>>.Kind => ScriptValueKind.SoftObject;
    public static TSoftObjectPtr<T> FromPath(string path) => new(path);
    public string Path => _path.Value;
    public bool IsNull => Path.Length == 0;
    public override string ToString() => Path;
}

/// <summary>A native or Blueprint class path that may refer to an unloaded class.</summary>
public readonly record struct TSoftClassPtr<T> : IScriptPath<TSoftClassPtr<T>> where T : class
{
    private readonly SoftPath _path;
    private TSoftClassPtr(string path) => _path = new SoftPath(path, isClass: true);
    static ScriptValueKind IScriptPath<TSoftClassPtr<T>>.Kind => ScriptValueKind.SoftClass;
    public static TSoftClassPtr<T> FromPath(string path) => new(path);
    public string Path => _path.Value;
    public bool IsNull => Path.Length == 0;
    public override string ToString() => Path;
}

internal readonly struct SoftPath : IEquatable<SoftPath>
{
    private readonly string? _value;
    internal string Value => _value ?? "";

    internal SoftPath(string path, bool isClass)
    {
        StructText.Validate(path);
        if (path.Length == 0) return;
        if (path.Length > (ActorBehavior.MaxPropertyElements - 6) / 2 || !Valid(path, isClass))
            throw new ArgumentException($"Expected a full UE soft {(isClass ? "class" : "object")} path.", nameof(path));
        _value = path;
    }

    // Validate names before UE interns them. Do not require that the package is mounted or loaded.
    private static bool Valid(string path, bool isClass)
    {
        int dot = path.IndexOf('.');
        // Reserve room for the package prefix UE may add when duplicating the level for PIE.
        if (dot is < 4 or > 1005 || path[0] != '/' || path[dot - 1] == '/' || path.Any(char.IsControl) ||
            !path.AsSpan(1, dot - 1).Contains('/') || path.Contains("//", StringComparison.Ordinal) ||
            path.AsSpan(0, dot).ContainsAny("\\:*?\"<>|' ,.&!~\n\r\t@#")) return false;
        var asset = path.AsSpan(dot + 1);
        int colon = asset.IndexOf(':');
        if (colon >= 0)
        {
            if (isClass) return false;
            var subPath = asset[(colon + 1)..];
            foreach (var segment in subPath.Split('.'))
                if (!ValidName(subPath[segment])) return false;
            asset = asset[..colon];
        }
        return ValidName(asset) && (!isClass || path.StartsWith("/Script/", StringComparison.Ordinal) ||
            asset.EndsWith("_C", StringComparison.Ordinal));
    }

    private static bool ValidName(ReadOnlySpan<char> name) => name.Length is > 0 and < 1024 &&
        !name.ContainsAny("\\?*<>\"' ,/.:|&!~\n\r\t@#(){}[]=;^%$\u0060") && !FName.IsNoneSpelling(name);

    public bool Equals(SoftPath other) => ScriptContainers.FStringComparer.Instance.Equals(Value, other.Value);
    public override bool Equals(object? obj) => obj is SoftPath other && Equals(other);
    public override int GetHashCode() => ScriptContainers.FStringComparer.Instance.GetHashCode(Value);
}

public sealed partial class ActorWorld
{
    /// <summary>Load a supported asset through the existing cooked asset loader.</summary>
    public T Load<T>(TSoftObjectPtr<T> asset) where T : UObject => Load<T>(asset.Path);

    /// <summary>Load a supported asset on the same schedule as the string-path overload.</summary>
    public ValueTask<T> LoadAsync<T>(TSoftObjectPtr<T> asset, CancellationToken cancellationToken = default) where T : UObject =>
        LoadAsync<T>(asset.Path, cancellationToken);
}
