using System.Globalization;
using System.Reflection;
using System.Text;
using Orbit.Bindings;
using Camera = Orbit.Bindings.CameraDefaultsAttribute;
using Character = Orbit.Bindings.CharacterDefaultsAttribute;

namespace Orbit.Contracts;

internal sealed record ScriptActorDefaults(string? RootName, string[] Tags, ScriptTickGroup TickGroup)
{
    internal void AppendTo(StringBuilder shape)
    {
        // Root names and tags cannot contain the schema separators ':' or '|'.
        shape.Append("|actor-defaults:").Append(RootName).Append(':').Append(TickGroup);
        foreach (var tag in Tags) shape.Append(':').Append(tag);
    }
}

// Attribute instances cannot distinguish an explicit zero/false from an omitted
// named argument. Use the compiler's data for the editor, native code and schema.
internal sealed class ScriptOverrides
{
    private readonly SortedDictionary<string, object> _values = new(StringComparer.Ordinal);
    internal IReadOnlyDictionary<string, object> Values => _values;

    internal float? Float(string key) => _values.TryGetValue(key, out var value) ? (float)value : null;

    internal static ScriptOverrides? Read(CustomAttributeData data, string owner)
    {
        if (data.NamedArguments.Count == 0) return null;
        var settings = new ScriptOverrides();
        foreach (var entry in data.NamedArguments)
        {
            var key = entry.MemberName;
            var value = entry.TypedValue.Value;
            if (value is not bool && (value is not float number || !ValidFloat(key, number)))
                throw new InvalidDataException($"Invalid {key} on {owner}.");
            settings._values.Add(key, value);
        }
        return settings;
    }

    private static bool ValidFloat(string key, float value) => float.IsFinite(value) && key switch
    {
        nameof(Character.CapsuleRadius) or nameof(Character.CapsuleHalfHeight) => value > 0,
        nameof(Character.MaxWalkSpeed) or nameof(Character.MaxAcceleration) or nameof(Character.BrakingDecelerationWalking)
            or nameof(Character.MaxStepHeight) or nameof(Camera.MotionBlurAmount) or nameof(Camera.BloomIntensity) => value >= 0,
        nameof(Camera.FieldOfView) => value is >= .001f and <= 360,
        _ => true
    };

    internal ScriptOverrides WithOverrides(ScriptOverrides declared)
    {
        var result = new ScriptOverrides();
        foreach (var pair in _values) result._values.Add(pair.Key, pair.Value);
        foreach (var pair in declared._values) result._values[pair.Key] = pair.Value;
        return result;
    }

    internal void AppendTo(StringBuilder shape, string kind)
    {
        shape.Append('|').Append(kind);
        foreach (var (key, value) in _values)
            shape.Append(':').Append(key).Append('=').Append(value is float number
                ? number.ToString("R", CultureInfo.InvariantCulture) : value is true ? "true" : "false");
    }
}

internal sealed partial class ScriptSurface
{
    internal ScriptActorDefaults? ActorDefaults { get; }
    internal bool RootNameConflict { get; }

    private ScriptActorDefaults? ResolveActorDefaults(Type type, ScriptActorDefaults? inherited)
    {
        // Subobject names are case-insensitive, including components declared on descendants.
        if (inherited?.RootName is { } root && Components.Skip(InheritedComponentCount)
                .Any(c => c.Name.Equals(root, StringComparison.OrdinalIgnoreCase)))
            throw new InvalidDataException($"Default component conflicts with inherited RootName '{root}' on {type.FullName}.");
        if (type.GetCustomAttribute<ActorDefaultsAttribute>(false) is not { } defaults) return inherited;
        if (!IsActor)
            throw new InvalidDataException($"[ActorDefaults] requires a [UClass] actor on {type.FullName}.");
        if (defaults.RootName is { } name)
        {
            if (ActorBase != ScriptActorBase.Actor)
                throw new InvalidDataException($"RootName requires a plain AActor on {type.FullName}.");
            if (ManagedBase != null)
                throw new InvalidDataException($"Declare RootName on the first [UClass] in the hierarchy of {type.FullName}.");
            if (Components.Any(c => c.IsRoot))
                throw new InvalidDataException($"RootName conflicts with [DefaultComponent(Root = true)] on {type.FullName}.");
            if (!ValidName(name, tag: false) || name.Equals("OrbitActorBridge", StringComparison.OrdinalIgnoreCase) ||
                Components.Any(c => c.Name.Equals(name, StringComparison.OrdinalIgnoreCase)))
                throw new InvalidDataException($"Invalid or conflicting RootName on {type.FullName}.");
        }
        if (!Enum.IsDefined(defaults.TickGroup))
            throw new InvalidDataException($"Invalid TickGroup on {type.FullName}.");
        if (defaults.Tags == null)
            throw new InvalidDataException($"Tags cannot be null on {type.FullName}.");
        var declared = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var tag in defaults.Tags)
            if (!ValidName(tag, tag: true) || !declared.Add(tag))
                throw new InvalidDataException($"Invalid or duplicate actor tag on {type.FullName}.");

        if (defaults.RootName == null && defaults.Tags.Length == 0 && defaults.TickGroup == ScriptTickGroup.Inherit)
            return inherited;
        // Mirror the C++ constructor chain: AddUnique preserves the first spelling,
        // and an omitted tick group leaves the parent's actor and script ticks alone.
        var tags = inherited == null ? defaults.Tags :
            inherited.Tags.Concat(defaults.Tags).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
        var tick = defaults.TickGroup == ScriptTickGroup.Inherit && inherited != null ? inherited.TickGroup : defaults.TickGroup;
        return new(defaults.RootName ?? inherited?.RootName, tags, tick);

        static bool ValidName(string? name, bool tag) =>
            !string.IsNullOrEmpty(name) && name.Length < 1024 && !name.Equals("None", StringComparison.OrdinalIgnoreCase) &&
            name.All(c => char.IsLetterOrDigit(c) || c is '_' or '-' || (tag && c == '.'));
    }

    internal ScriptOverrides? DeclaredCharacterDefaults { get; }
    internal ScriptOverrides? CharacterDefaults { get; }

    private (ScriptOverrides? Declared, ScriptOverrides? Effective) ResolveCharacterDefaults(Type type, ScriptOverrides? parent)
    {
        var data = type.CustomAttributes.FirstOrDefault(a => a.AttributeType == typeof(Character));
        if (data == null) return (null, parent);
        if (ActorBase != ScriptActorBase.Character)
            throw new InvalidDataException($"[CharacterDefaults] requires a [UClass] ACharacter on {type.FullName}.");
        var declared = ScriptOverrides.Read(data, type.Name);
        if (declared == null) return (null, parent);
        var effective = parent?.WithOverrides(declared) ?? declared;
        if (effective.Float(nameof(Character.CapsuleRadius)) > effective.Float(nameof(Character.CapsuleHalfHeight)))
            throw new InvalidDataException($"CapsuleHalfHeight must be at least CapsuleRadius on {type.Name}.");
        return (declared, effective);
    }
}
