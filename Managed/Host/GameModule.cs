using System.Reflection;
using System.Runtime.Loader;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed partial class GameModule : AssemblyLoadContext
{
    internal IGameEntry Game { get; private set; } = null!;
    private string? _blueprintStamp;
    internal string BlueprintStamp => _blueprintStamp ??=
        BlueprintCompatibility.Stamp(Game.GetType().Assembly.GetTypes());
    private Dictionary<string, byte[]>? _images;
    private readonly Dictionary<string, Assembly> _libraries = new(StringComparer.OrdinalIgnoreCase);
    internal bool IsFeature => _libraries.Count != 0;
    internal IEnumerable<Type> SubsystemTypes()
    {
        // Restrict discovery to the exact assemblies accepted by ResolveScript, including optional game modes.
        IEnumerable<Assembly> libraries = IsFeature ? _libraries.Values : [Game.GetType().Assembly];
        return libraries.SelectMany(library => library.GetExportedTypes())
            .Where(type => !type.IsAbstract && !type.IsGenericType && type.IsSubclassOf(typeof(USubsystem)) &&
                type.IsDefined(typeof(UClassAttribute), inherit: false))
            .OrderBy(type => type.FullName, StringComparer.Ordinal);
    }
#if ORBIT_EDITOR
    private MethodUpdates Methods { get; set; } = null!;
    internal int UpdateMethods(int slot) => Methods.Update(Game.GetType().Assembly, slot, _libraries);
#endif

    private GameModule() : base(isCollectible: true)
    {
    }

    internal static Assembly? HostAssembly(AssemblyName assemblyName)
    {
        // hostfxr can load the contracts outside AssemblyLoadContext.Default.
        foreach (Assembly shared in new[] { typeof(IGameEntry).Assembly, typeof(ActorWorld).Assembly })
        {
            if (AssemblyName.ReferenceMatchesDefinition(assemblyName, shared.GetName()))
            {
                return shared;
            }
        }
        return null;
    }

    protected override Assembly? Load(AssemblyName assemblyName)
    {
        if (HostAssembly(assemblyName) is { } shared) return shared;
#if ORBIT_STANDALONE
        if (GameplayCatalog.ResolveShared(assemblyName) is { } common) return common;
#endif
        if (assemblyName.Name is { } name)
        {
            if (_libraries.TryGetValue(name, out var library)) return library;
            if (_images?.ContainsKey(name) == true) return LoadPrivate(name);
        }
        return null;
    }

    private Assembly LoadPrivate(string name)
    {
        if (_libraries.TryGetValue(name, out var library)) return library;
        var assembly = LoadFromStream(new MemoryStream(_images![name], writable: false));
        if (assembly.GetName().Name != name)
            throw new InvalidDataException($"Gameplay DLL identity mismatch: {name}.");
        _libraries.Add(name, assembly);
        return assembly;
    }

    internal Type ResolveScript(string name)
    {
        if (!IsFeature)
        {
            var entry = Game.GetType().Assembly;
            var script = entry.GetType(name, throwOnError: true)!;
            return script.Assembly == entry ? script : throw new TypeLoadException($"Unexpected forwarded type '{name}'.");
        }
        Type? found = null;
        foreach (var library in _libraries.Values)
        {
            var type = library.GetType(name);
            if (type == null || type.Assembly != library) continue;
            if (found != null) throw new TypeLoadException($"Ambiguous gameplay script '{name}'.");
            found = type;
        }
        return found ?? throw new TypeLoadException($"No script '{name}' in the active gameplay package.");
    }

    static partial void ResolveDirectory(int version, ref string directory);

    private Assembly LoadGame(int version, Stream? startup)
    {
#if ORBIT_STANDALONE
        if (WidgetHandle.World is { } world && GameplayCatalog.Current is { } catalog &&
            catalog.Resolve(world) is { } feature)
        {
            if (version != 1) throw new InvalidOperationException("Legacy patches cannot replace gameplay packages.");
            _images = catalog.ReadCode(world, feature);
            var entry = LoadPrivate(feature.Entry);
            foreach (var name in _images.Keys) LoadPrivate(name);
#if ORBIT_EDITOR
            Methods = new MethodUpdates(_images);
#endif
            _images = null;
            return entry;
        }
#endif
        var directory = Path.GetDirectoryName(typeof(GameModule).Assembly.Location)!;
        ResolveDirectory(version, ref directory);
        string path = Path.Combine(directory, version == 2 ? "Patch" : "", "Orbit.Game.dll");
        using var stream = startup ?? File.OpenRead(path);
#if ORBIT_EDITOR
        // A later compile may replace the file. Always build deltas against the loaded image.
        var image = new byte[stream.Length];
        stream.ReadExactly(image);
        var game = LoadFromStream(new MemoryStream(image));
        Methods = new MethodUpdates(image);
#else
        var game = LoadFromStream(stream);
#endif
        if (game.GetName().Name != "Orbit.Game") throw new InvalidDataException("Expected Orbit.Game.");
        return game;
    }

#if ORBIT_STANDALONE && !ORBIT_EDITOR && !ORBIT_SERVER
    private StartupUpdate? _startup;
#endif

    internal static GameModule CreateInitial()
    {
#if ORBIT_STANDALONE && !ORBIT_EDITOR && !ORBIT_SERVER
        if (WidgetHandle.World is { } world && GameplayCatalog.Current?.Resolve(world) == null)
        {
            string saved = world.GetSavedDirectory();
            while (StartupUpdate.Open(saved, Console.Error.WriteLine) is { } candidate)
            {
                try
                {
                    // Check startup updates against the shipped game, never the previously
                    // downloaded candidate. Loading metadata does not construct the entry.
                    string expected = BuiltInBlueprintStamp();
                    var loaded = Create(candidate.Version, candidate.OpenImage(), expected);
                    loaded._startup = candidate;
                    return loaded;
                }
                catch (Exception error)
                {
                    Console.Error.WriteLine($"Orbit update could not load version {candidate.Version}: {error.Message}");
                    candidate.Reject(Console.Error.WriteLine);
                }
            }
        }
#endif
        return Create(1);
    }

    internal void FinishStartup(bool success)
    {
#if ORBIT_STANDALONE && !ORBIT_EDITOR && !ORBIT_SERVER
        if (success) _startup?.Confirm(Console.Error.WriteLine);
        else _startup?.Reject(Console.Error.WriteLine);
        _startup = null;
#endif
    }

    private static string BuiltInBlueprintStamp()
    {
        var context = new GameModule();
        try { return BlueprintCompatibility.Stamp(context.LoadGame(1, null).GetTypes()); }
        finally { context.Retire(); }
    }

    internal static GameModule Create(int version, Stream? startup = null, string? expectedBlueprints = null)
    {
        var context = new GameModule();
        try
        {
            var game = context.LoadGame(version, startup);
            if (expectedBlueprints != null)
            {
                context._blueprintStamp = BlueprintCompatibility.Stamp(game.GetTypes());
                if (!string.Equals(expectedBlueprints, context._blueprintStamp, StringComparison.Ordinal))
                    throw new InvalidDataException("Blueprint member or value layout changed. Rebuild the package.");
            }
#if ORBIT_STANDALONE
            var types = game.GetExportedTypes().Where(type => type.IsClass && !type.IsAbstract &&
                !type.ContainsGenericParameters && type.IsAssignableTo(typeof(IGameEntry))).ToArray();
            if (types.Length != 1 || types[0].GetConstructor(Type.EmptyTypes) == null)
            {
                throw new InvalidDataException("Expected exactly one public concrete IGameEntry with a public parameterless constructor.");
            }
            var type = types[0];
#else
            var type = game.GetType("Orbit.Game.GameEntry", throwOnError: true)!;
#endif
            context.Game = (IGameEntry)Activator.CreateInstance(type)!;
            if (context.Game.Version != version || context.Game.BindingSchema != ActorWorld.Schema)
            {
                throw new InvalidDataException("Patch version or binding schema mismatch.");
            }
            return context;
        }
        catch
        {
            context.Retire();
            throw;
        }
    }

    internal void Retire()
    {
        Game = null!;
        _images = null;
        _libraries.Clear();
        Unload();
    }
}
