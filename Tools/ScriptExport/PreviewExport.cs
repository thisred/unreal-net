using System.Reflection;
using Orbit.Bindings;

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
                string name = preview.Name;
                if (string.IsNullOrEmpty(name) || name.Length > 128 ||
                    name.Any(c => !char.IsAsciiLetterOrDigit(c) && c != '_' && c != '-') ||
                    name.ToUpperInvariant() is "CON" or "PRN" or "AUX" or "NUL" ||
                    (name.Length == 4 && char.IsAsciiDigit(name[3]) && name[..3].ToUpperInvariant() is "COM" or "LPT"))
                    throw new InvalidDataException($"Invalid editor preview name on {type.FullName}.{method.Name}.");
                if (!method.IsStatic || method.ContainsGenericParameters || method.GetParameters().Length != 0 ||
                    method.ReturnType != typeof(ScenePreview))
                    throw new InvalidDataException($"{type.FullName}.{method.Name} must be a static parameterless ScenePreview factory.");
                if (!names.Add(name)) throw new InvalidDataException($"Duplicate editor preview name '{name}'.");
                if (!factories.TryAdd(type, (name, method)))
                    throw new InvalidDataException($"Only one editor preview factory is allowed on {type.FullName}.");
            }
        }
        return factories;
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
