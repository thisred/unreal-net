using System.Reflection;
using System.Runtime.Loader;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed partial class GameModule : AssemblyLoadContext
{
    internal IGameEntry Game { get; private set; } = null!;
#if ORBIT_EDITOR
    internal MethodUpdates Methods { get; private set; } = null!;
#endif

    private GameModule() : base(isCollectible: true)
    {
    }

    protected override Assembly? Load(AssemblyName assemblyName)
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

    static partial void ResolveDirectory(int version, ref string directory);

    internal static GameModule Create(int version)
    {
        var directory = Path.GetDirectoryName(typeof(GameModule).Assembly.Location)!;
        ResolveDirectory(version, ref directory);
        string path = Path.Combine(directory, version == 2 ? "Patch" : "", "Orbit.Game.dll");
        using var stream = File.OpenRead(path);
        var context = new GameModule();
        try
        {
#if ORBIT_EDITOR
            // A later compile may replace the file. Always build deltas against the loaded image.
            var image = new byte[stream.Length];
            stream.ReadExactly(image);
            var game = context.LoadFromStream(new MemoryStream(image));
            context.Methods = new MethodUpdates(image);
#else
            var game = context.LoadFromStream(stream);
#endif
            if (game.GetName().Name != "Orbit.Game")
            {
                throw new InvalidDataException("Expected Orbit.Game.");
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
        Unload();
    }
}
