using System.Globalization;

namespace Orbit.Bindings;

/// <summary>A UE name. Equality folds ASCII letters and preserves case in the displayed spelling.</summary>
public readonly struct FName : IEquatable<FName>
{
    private readonly string? _spelling;

    public FName(string? value)
    {
        if (string.IsNullOrEmpty(value)) return;
        ArgumentOutOfRangeException.ThrowIfGreaterThanOrEqual(value.Length, 1024);
        StructText.Validate(value);
        if (IsNoneSpelling(value)) return;
        _spelling = value;
    }

    internal static bool IsNoneSpelling(ReadOnlySpan<char> value)
    {
        if (value.IsEmpty || value is ['N' or 'n', 'O' or 'o', 'N' or 'n', 'E' or 'e']) return true;
        // UE strips a numeric suffix before interning the base. A suffix with no base is NAME_None.
        return value[0] == '_' && value.Length is >= 2 and <= 11 && (value.Length == 2 || value[1] != '0') &&
            int.TryParse(value[1..], NumberStyles.None, CultureInfo.InvariantCulture, out int suffix) && suffix < int.MaxValue;
    }

    public static FName None => default;
    public bool IsNone => _spelling == null;
    internal string WireName => _spelling ?? "";
    public override string ToString() => _spelling ?? "None";
    public bool Equals(FName other) => ScriptContainers.FStringComparer.Instance.Equals(_spelling, other._spelling);
    public override bool Equals(object? obj) => obj is FName other && Equals(other);
    public override int GetHashCode() => ScriptContainers.FStringComparer.Instance.GetHashCode(WireName);
    public static bool operator ==(FName left, FName right) => left.Equals(right);
    public static bool operator !=(FName left, FName right) => !left.Equals(right);
}

public readonly record struct FPrimaryAssetType(FName Name)
{
    public FPrimaryAssetType(string name) : this(new FName(name)) { }
    public override string ToString() => Name.ToString();
}

public readonly record struct FPrimaryAssetId(FPrimaryAssetType PrimaryAssetType, FName PrimaryAssetName)
{
    public FPrimaryAssetId(string type, string name) : this(new FPrimaryAssetType(type), new FName(name)) { }
    public bool IsValid => !PrimaryAssetType.Name.IsNone && !PrimaryAssetName.IsNone;
    public override string ToString() => IsValid ? $"{PrimaryAssetType}:{PrimaryAssetName}" : "";
}

/// <summary>A gameplay tag name. UE checks non-empty tags against the project's registry on transfer.</summary>
public readonly record struct FGameplayTag(FName Name)
{
    public FGameplayTag(string name) : this(new FName(name)) { }
    public static FGameplayTag Empty => default;
    public bool IsEmpty => Name.IsNone;
    public override string ToString() => Name.ToString();
}

/// <summary>A snapshot of explicit tags. UE reconstructs parent tags on import.</summary>
public readonly struct FGameplayTagContainer
{
    private readonly FGameplayTag[]? _tags;
    public ReadOnlySpan<FGameplayTag> Tags => _tags;
    public int Count => Tags.Length;
    public bool HasTagExact(FGameplayTag tag) => Tags.Contains(tag);
    public FGameplayTagContainer(params FGameplayTag[] tags)
    {
        ArgumentNullException.ThrowIfNull(tags);
        if (tags.Length > 4096 || Array.Exists(tags, tag => tag.IsEmpty))
            throw new ArgumentException("Use at most 4096 non-empty gameplay tags.", nameof(tags));
        _tags = tags.Distinct().ToArray();
    }
}

/// <summary>A display snapshot and its UE text history. New literals are culture invariant.</summary>
public readonly struct FText : IEquatable<FText>
{
    private readonly string? _display;
    private readonly string? _history;

    public FText(string value)
    {
        StructText.Validate(value);
        _display = value;
    }

    // History is opaque and originates from UE. Never parse a user-supplied literal as a text expression.
    internal FText(string display, string history)
    {
        _display = display;
        _history = history.Length == 0 ? null : history;
    }

    public static FText Empty => default;
    public string DisplayString => _display ?? "";
    public bool IsEmpty => DisplayString.Length == 0;
    // UE exports a plain FromString value as a quoted literal in the editor. Keep it
    // for round-tripping but compare it like an invariant string, including GetEmpty().
    public bool HasHistory => _history != null && _history[0] != '"';
    internal string History => _history ?? "";
    public override string ToString() => DisplayString;
    public bool HasSameDisplayString(FText other) => DisplayString == other.DisplayString;

    /// <summary>Compares preserved UE histories, or ordinal display strings for two literal values.</summary>
    public bool Equals(FText other) => HasHistory == other.HasHistory &&
        (HasHistory ? _history == other._history : HasSameDisplayString(other));
    public override bool Equals(object? obj) => obj is FText other && Equals(other);
    public override int GetHashCode() => HashCode.Combine(HasHistory, HasHistory ? _history : DisplayString);
    public static bool operator ==(FText left, FText right) => left.Equals(right);
    public static bool operator !=(FText left, FText right) => !left.Equals(right);
}
