using System.Globalization;
using System.Reflection;
using System.Text;
using Orbit.Bindings;
using Camera = Orbit.Bindings.CameraDefaultsAttribute;
using Character = Orbit.Bindings.CharacterDefaultsAttribute;

namespace Orbit.Contracts;

// Read only metadata here. Binding a script or comparing a candidate must never invoke a preview factory.
internal sealed record ScriptEditorPreview(string Name, string LightScaleProperty, MethodInfo Method)
{
    internal static ScriptEditorPreview? Read(MethodInfo method)
    {
        var type = method.DeclaringType!;
        if (method.GetCustomAttribute<EditorPreviewAttribute>(false) is not { } preview) return null;
        if (type.IsAssignableTo(typeof(UObject)))
            throw new InvalidDataException($"[EditorPreview] is not supported on a UObject: {type.FullName}.{method.Name}.");
        if (type.IsAssignableTo(typeof(UActorComponent)))
            throw new InvalidDataException($"[EditorPreview] is not supported on a component: {type.FullName}.{method.Name}.");
        string name = preview.Name;
        if (string.IsNullOrEmpty(name) || name.Length > 128 ||
            name.Any(c => !char.IsAsciiLetterOrDigit(c) && c != '_' && c != '-') ||
            name.ToUpperInvariant() is "CON" or "PRN" or "AUX" or "NUL" ||
            (name.Length == 4 && char.IsAsciiDigit(name[3]) && name[..3].ToUpperInvariant() is "COM" or "LPT"))
            throw new InvalidDataException($"Invalid editor preview name on {type.FullName}.{method.Name}.");
        if (!method.IsStatic || method.ContainsGenericParameters || method.GetParameters().Length != 0 ||
            method.ReturnType != typeof(ScenePreview))
            throw new InvalidDataException($"{type.FullName}.{method.Name} must be a static parameterless ScenePreview factory.");
        if (preview.LightScaleProperty is { } property)
        {
            if (!type.IsDefined(typeof(UClassAttribute), false) || !type.IsAssignableTo(typeof(AActor)) ||
                !type.GetProperties(BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance).Any(p => p.Name == property && p.PropertyType == typeof(float) &&
                    p.IsDefined(typeof(UPropertyAttribute)) && p.GetMethod is { IsPublic: true }))
                throw new InvalidDataException($"LightScaleProperty must name a float UProperty on {type.FullName}.");
        }
        return new(name, preview.LightScaleProperty ?? "", method);
    }
}

internal sealed record ScriptActorDefaults(string? RootName, string[] Tags, ScriptTickGroup TickGroup, bool BlueprintRoot)
{
    internal void AppendTo(StringBuilder shape)
    {
        // Root names and tags cannot contain the schema separators ':' or '|'.
        shape.Append("|actor-defaults:").Append(RootName).Append(':').Append(TickGroup);
        if (BlueprintRoot) shape.Append("|blueprint-root");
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
    internal ScriptEditorPreview? EditorPreview { get; }
    internal bool RootNameConflict { get; }

    private ScriptActorDefaults? ResolveActorDefaults(Type type, ScriptActorDefaults? inherited)
    {
        if (inherited?.BlueprintRoot == true && Components.Count != 0)
            throw new InvalidDataException($"Inherited BlueprintRoot conflicts with default components on {type.FullName}.");
        // Subobject names are case-insensitive, including components declared on descendants.
        if (inherited?.RootName is { } root && Components.Skip(InheritedComponentCount)
                .Any(c => c.Name.Equals(root, StringComparison.OrdinalIgnoreCase)))
            throw new InvalidDataException($"Default component conflicts with inherited RootName '{root}' on {type.FullName}.");
        if (type.GetCustomAttribute<ActorDefaultsAttribute>(false) is not { } defaults) return inherited;
        if (!IsActor)
            throw new InvalidDataException($"[ActorDefaults] requires a [UClass] actor on {type.FullName}.");
        if (defaults.BlueprintRoot && (ActorBase is not (ScriptActorBase.Actor or ScriptActorBase.Pawn) ||
            NativeActorRoot != null || ManagedBase != null || defaults.RootName != null || Components.Count != 0))
            throw new InvalidDataException($"BlueprintRoot requires a plain Actor or Pawn with no native root or default components on {type.FullName}.");
        if (defaults.RootName is { } name)
        {
            if (ActorBase != ScriptActorBase.Actor || NativeActorRoot != null)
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

        if (!defaults.BlueprintRoot && defaults.RootName == null && defaults.Tags.Length == 0 && defaults.TickGroup == ScriptTickGroup.Inherit)
            return inherited;
        // Mirror the C++ constructor chain: AddUnique preserves the first spelling,
        // and an omitted tick group leaves the parent's actor and script ticks alone.
        var tags = inherited == null ? defaults.Tags :
            inherited.Tags.Concat(defaults.Tags).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
        var tick = defaults.TickGroup == ScriptTickGroup.Inherit && inherited != null ? inherited.TickGroup : defaults.TickGroup;
        return new(defaults.RootName ?? inherited?.RootName, tags, tick, defaults.BlueprintRoot || inherited?.BlueprintRoot == true);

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
