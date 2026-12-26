using System.Reflection;
using System.Text;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static class ActorDefaultsEmitter
{
    internal static string Initializer(Type type, ScriptSurface surface)
    {
        // Suppress the native OrbitRoot only in the constructor that creates its replacement.
        if (surface.Components.Any(c => c.IsRoot && c.Property.DeclaringType == type) ||
            type.GetCustomAttribute<ActorDefaultsAttribute>(false)?.BlueprintRoot == true)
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
