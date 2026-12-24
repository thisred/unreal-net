using System.Runtime.Loader;
using Orbit.Host;

var folder = args.Single();
var context = new AssemblyLoadContext("FeatureTest", true);
var images = new[] { "Game.Entry", "Game.Rules" }.ToDictionary(name => name,
    name => File.ReadAllBytes(Path.Combine(folder, $"artifacts/bin/Entry/release/{name}.dll")));
var libraries = images.ToDictionary(pair => pair.Key, pair => context.LoadFromStream(new MemoryStream(pair.Value)));
var entry = libraries["Game.Entry"];
var type = entry.GetType("Player", throwOnError: true)!;
var score = type.GetMethod("Score")!.CreateDelegate<Func<int>>(Activator.CreateInstance(type));
var methods = new MethodUpdates(images);
Func<int, int> update = slot => methods.Update(entry, slot, libraries);
var player = Path.Combine(folder, "Entry/Player.cs");
var rules = Path.Combine(folder, "Rules/Rules.cs");

void Expect(int status, int value, string? rejection = null)
{
    int result = -1;
    try
    {
        result = update(0);
        var deadline = DateTime.UtcNow.AddSeconds(30);
        while (result == 1 && DateTime.UtcNow < deadline)
        {
            Thread.Sleep(5);
            result = update(1);
        }
    }
    catch (InvalidOperationException error) when (rejection != null && error.Message.Contains(rejection))
    {
        result = -1;
    }
    if (result != status || score() != value)
        throw new InvalidDataException($"Expected status {status}, score {value}. Got {result}, {score()}.");
}

Expect(2, 11);
File.WriteAllText(rules, "public static class Rules { public static int Bonus() => 2; }");
Expect(0, 12);
File.WriteAllText(player, "public sealed class Player { public int Score() => 20 + Rules.Bonus(); }");
Expect(0, 22);
File.WriteAllText(rules, "public static class Rules { public static int Bonus() => 3; }");
File.WriteAllText(player, "public sealed class Player { public int Score() => 30 + Rules.Bonus(); }");
Expect(-1, 22, "one assembly at a time");
File.WriteAllText(player, "public sealed class Player { public int Score() => 20 + Rules.Bonus(); }");
var original = libraries["Game.Rules"];
libraries["Game.Rules"] = new AssemblyLoadContext("OtherTest", true)
    .LoadFromStream(new MemoryStream(images["Game.Rules"]));
Expect(-1, 22, "no longer matches");
libraries["Game.Rules"] = original;
Expect(0, 23);
File.WriteAllText(player, "public sealed class Player { public int Score(int x) => x; }");
Expect(-1, 23, "only existing method bodies");
Console.WriteLine("PASS  existing delegate, private DLL + entry deltas, atomic refusal, load-context and signature checks.");

byte[] image = File.ReadAllBytes(Path.Combine(folder, "legacy/bin/Rules/release/Orbit.Game.dll"));
var legacy = new AssemblyLoadContext("SingleDllTest", true).LoadFromStream(new MemoryStream(image));
var single = new MethodUpdates(image);
update = slot => single.Update(legacy, slot);
score = legacy.GetType("Rules", true)!.GetMethod("Bonus")!.CreateDelegate<Func<int>>();
Expect(0, 3);
Expect(2, 3);
Console.WriteLine("PASS  legacy Orbit.Game single-DLL method update.");
