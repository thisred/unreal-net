using System.Reflection;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static class PreviewExport
{
    private const BindingFlags Declared = BindingFlags.Public | BindingFlags.NonPublic |
        BindingFlags.Instance | BindingFlags.Static | BindingFlags.DeclaredOnly;

    // Scan metadata only. Schema checks, including hot reload, must never run a scene factory.
    internal static Dictionary<Type, (string Name, MethodInfo Method)> Collect(IEnumerable<Type> types)
    {
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var factories = new Dictionary<Type, (string, MethodInfo)>();
        foreach (var type in types)
        {
            foreach (var method in type.GetMethods(Declared))
            {
                if (method.GetCustomAttribute<EditorPreviewAttribute>(false) is not { } preview) continue;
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
                        !type.GetProperties(Declared & ~BindingFlags.DeclaredOnly).Any(p => p.Name == property && p.PropertyType == typeof(float) &&
                            p.IsDefined(typeof(UPropertyAttribute)) && p.GetMethod is { IsStatic: false }))
                        throw new InvalidDataException($"LightScaleProperty must name a float UProperty on {type.FullName}.");
                }
                if (!names.Add(name)) throw new InvalidDataException($"Duplicate editor preview name '{name}'.");
                if (!factories.TryAdd(type, (name, method)))
                    throw new InvalidDataException($"Only one editor preview factory is allowed on {type.FullName}.");
            }
        }
        // OnConstruction chains through Super. Two factories would build the same actor's preview twice.
        foreach (var type in factories.Keys.Where(t => t.IsAssignableTo(typeof(AActor))))
            for (var parent = type.BaseType; parent != null; parent = parent.BaseType)
                if (factories.ContainsKey(parent))
                    throw new InvalidDataException($"Only one editor preview factory is allowed in the hierarchy of {type.FullName}.");
        return factories;
    }

    internal static string? Arguments((string Name, MethodInfo Method) factory)
    {
        if (factory.Method == null) return null;
        var scale = factory.Method.GetCustomAttribute<EditorPreviewAttribute>()!.LightScaleProperty;
        return $"TEXT(\"{factory.Name}\")" + (scale == null ? "" : $", this->{scale}");
    }

    internal static void Write(IEnumerable<Type> types, string directory)
    {
        foreach (var (name, method) in Collect(types).Values)
        {
            try
            {
                var scene = method.CreateDelegate<Func<ScenePreview>>()();
                if (scene == null) throw new InvalidDataException("The scene factory returned null.");
                scene.Write(Path.Combine(directory, name + ".preview"));
            }
            catch (Exception error)
            {
                throw new InvalidDataException($"Editor preview {name} failed in {method.DeclaringType}.{method.Name}: {error.Message}", error);
            }
        }
    }
}
