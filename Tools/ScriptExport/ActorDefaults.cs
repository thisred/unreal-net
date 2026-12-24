using System.Reflection;
using System.Text;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static class ActorDefaultsEmitter
{
    internal static void Validate(Type type, ScriptSurface surface)
    {
        // The root subobject is constructed before any derived constructor can run.
        if (surface.IsActor && surface.ManagedBase != null)
        {
            var root = surface.ManagedBase;
            while (root.BaseType?.IsDefined(typeof(UClassAttribute), false) == true) root = root.BaseType;
            var inheritedName = root.GetCustomAttribute<ActorDefaultsAttribute>(false)?.RootName;
            if (inheritedName != null && surface.Components.Any(c => c.Name.Equals(inheritedName, StringComparison.OrdinalIgnoreCase)))
                throw new InvalidDataException($"Default component conflicts with inherited RootName '{inheritedName}' on {type.FullName}.");
        }
        if (type.GetCustomAttribute<ActorDefaultsAttribute>(false) is not { } defaults) return;
        if (!surface.IsActor)
            throw new InvalidDataException($"[ActorDefaults] requires a [UClass] actor on {type.FullName}.");
        if (defaults.RootName is { } name)
        {
            if (surface.ActorBase != ScriptActorBase.Actor)
                throw new InvalidDataException($"RootName requires a plain AActor on {type.FullName}.");
            if (surface.ManagedBase != null)
                throw new InvalidDataException($"Declare RootName on the first [UClass] in the hierarchy of {type.FullName}.");
            if (surface.Components.Any(c => c.IsRoot))
                throw new InvalidDataException($"RootName conflicts with [DefaultComponent(Root = true)] on {type.FullName}.");
            if (!ValidName(name, tag: false) || name.Equals("OrbitActorBridge", StringComparison.OrdinalIgnoreCase) ||
                surface.Components.Any(c => c.Name.Equals(name, StringComparison.OrdinalIgnoreCase)))
                throw new InvalidDataException($"Invalid or conflicting RootName on {type.FullName}.");
        }
        if (!Enum.IsDefined(defaults.TickGroup))
            throw new InvalidDataException($"Invalid TickGroup on {type.FullName}.");
        if (defaults.Tags == null)
            throw new InvalidDataException($"Tags cannot be null on {type.FullName}.");
        var tags = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var tag in defaults.Tags)
            if (!ValidName(tag, tag: true) || !tags.Add(tag))
                throw new InvalidDataException($"Invalid or duplicate actor tag on {type.FullName}.");
    }

    // Emit only literal-safe names. Dots may separate segments in gameplay labels, never subobject names.
    private static bool ValidName(string? name, bool tag) =>
        !string.IsNullOrEmpty(name) && name.Length < 1024 && !name.Equals("None", StringComparison.OrdinalIgnoreCase) &&
        name.All(c => char.IsLetterOrDigit(c) || c is '_' or '-' || (tag && c == '.'));

    internal static string Initializer(Type type, ScriptSurface surface)
    {
        // Suppress the native OrbitRoot only in the constructor that creates its replacement.
        if (surface.Components.Any(c => c.IsRoot && c.Property.DeclaringType == type))
            return " : Super(NAME_None)";
        return surface.IsActor && type.GetCustomAttribute<ActorDefaultsAttribute>(false)?.RootName is { } root
            ? $" : Super(FName(TEXT(\"{root}\")))" : "";
    }

    internal static string Generate(Type type, ScriptSurface surface)
    {
        if (!surface.IsActor || type.GetCustomAttribute<ActorDefaultsAttribute>(false) is not { } defaults) return "";
        var code = new StringBuilder();
        foreach (var tag in defaults.Tags)
            code.AppendLine($"        AActor::Tags.AddUnique(FName(TEXT(\"{tag}\")));");
        if (defaults.TickGroup != ScriptTickGroup.Inherit)
        {
            code.AppendLine($"        AActor::PrimaryActorTick.TickGroup = TG_{defaults.TickGroup};");
            code.AppendLine($"        IOrbitManagedOwner::SetScriptTickGroup(TG_{defaults.TickGroup});");
        }
        return code.ToString();
    }
}
