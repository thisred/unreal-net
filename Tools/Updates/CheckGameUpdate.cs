#!/usr/bin/env dotnet
#:property PublishAot=false
#:property TreatWarningsAsErrors=true
using System.Reflection;
using System.Runtime.Loader;
using System.Security.Cryptography;

// Use the packaged host's own compatibility rules, in a separate .NET 11
// process. Never construct game entries or load a game into PowerShell.
try
{
    if (args.Length != 2) throw new ArgumentException("Expected a Managed directory and a game DLL.");
    string root = Path.GetFullPath(args[0]);
    var shared = AssemblyLoadContext.Default;
    foreach (string name in new[] { "Orbit.Bindings", "Orbit.Contracts" })
        shared.LoadFromAssemblyPath(Path.Combine(root, name + ".dll"));
    var host = shared.LoadFromAssemblyPath(Path.Combine(root, "Orbit.Host.dll"));
    var stamp = host.GetType("Orbit.Host.BlueprintCompatibility")?
        .GetMethod("Stamp", BindingFlags.Static | BindingFlags.NonPublic)?
        .CreateDelegate<Func<IEnumerable<Type>, string>>() ??
        throw new InvalidDataException("This host predates Blueprint contract checks. Rebuild the package.");

    string Inspect(byte[] image)
    {
        var context = new AssemblyLoadContext(null, isCollectible: true);
        try
        {
            var game = context.LoadFromStream(new MemoryStream(image, writable: false));
            if (game.GetName().Name != "Orbit.Game") throw new InvalidDataException("Expected Orbit.Game.");
            return stamp(game.GetTypes());
        }
        finally { context.Unload(); }
    }

    var candidate = File.ReadAllBytes(args[1]);
    if (Inspect(File.ReadAllBytes(Path.Combine(root, "Orbit.Game.dll"))) != Inspect(candidate))
        throw new InvalidDataException("Blueprint member or value layout changed. Rebuild the package.");
    Console.WriteLine(Convert.ToHexString(SHA256.HashData(candidate)));
    return 0;
}
catch (Exception ex)
{
    Console.Error.WriteLine(ex.Message);
    return 1;
}
