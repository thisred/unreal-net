using System.Reflection;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static class PreviewExport
{
    private const BindingFlags Declared = BindingFlags.Public | BindingFlags.NonPublic |
        BindingFlags.Instance | BindingFlags.Static | BindingFlags.DeclaredOnly;

    // Scan metadata only. Schema checks, including hot reload, must never run a scene factory.
    internal static Dictionary<Type, ScriptEditorPreview> Collect(IEnumerable<Type> types)
    {
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var factories = new Dictionary<Type, ScriptEditorPreview>();
        foreach (var type in types)
        {
            foreach (var method in type.GetMethods(Declared))
            {
                if (ScriptEditorPreview.Read(method) is not { } preview) continue;
                if (!names.Add(preview.Name)) throw new InvalidDataException($"Duplicate editor preview name '{preview.Name}'.");
                if (!factories.TryAdd(type, preview))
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

    internal static string? Arguments(ScriptEditorPreview? factory)
    {
        if (factory == null) return null;
        var scale = factory.LightScaleProperty;
        return $"TEXT(\"{factory.Name}\")" + (scale.Length == 0 ? "" : $", this->{scale}");
    }

    internal static void Write(IEnumerable<Type> types, string directory)
    {
        foreach (var (name, _, method) in Collect(types).Values)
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
