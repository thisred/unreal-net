using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.Loader;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed class GameModule : AssemblyLoadContext
{
    internal IScanScreen Screen { get; private set; } = null!;

    private GameModule() : base(isCollectible: true)
    {
    }

    protected override Assembly? Load(AssemblyName assemblyName)
    {
        // hostfxr can load the contracts outside AssemblyLoadContext.Default.
        foreach (Assembly shared in new[] { typeof(IScanScreen).Assembly, typeof(OrbitPanel).Assembly })
        {
            if (AssemblyName.ReferenceMatchesDefinition(assemblyName, shared.GetName()))
            {
                return shared;
            }
        }
        return null;
    }

    internal static GameModule Create(int version, OrbitPanel view, ScanState state)
    {
        var directory = Path.GetDirectoryName(typeof(GameModule).Assembly.Location)!;
        if (version == 2 && RuntimeInformation.RuntimeIdentifier == "iossimulator-arm64"
            && Environment.GetEnvironmentVariable("ORBIT_IOS_PROBE") == "1"
            && Environment.GetEnvironmentVariable("ORBIT_PROBE") is { Length: > 0 } probe)
        {
            directory = probe;
        }
        string path = Path.Combine(directory, version == 2 ? "Patch" : "", "Orbit.Game.dll");
        using var stream = File.OpenRead(path);
        var context = new GameModule();
        try
        {
            var game = context.LoadFromStream(stream);
            if (game.GetName().Name != "Orbit.Game")
            {
                throw new InvalidDataException("Expected Orbit.Game.");
            }
            var type = game.GetType("Orbit.Game.ScanScreen", throwOnError: true)!;
            context.Screen = (IScanScreen)Activator.CreateInstance(type, view, state)!;
            if (context.Screen.Version != version || context.Screen.BindingSchema != OrbitPanel.Schema)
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
        try
        {
            Screen?.Dispose();
        }
        finally
        {
            Screen = null!;
            Unload();
        }
    }
}
