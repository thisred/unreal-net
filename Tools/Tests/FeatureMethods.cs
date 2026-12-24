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
        result = error is MethodBuildRequiredException ? 3 : -1;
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

// A declined batch must neither advance the method baseline nor apply its supported subset.
var extra = Path.Combine(folder, "Rules/Extras.cs");
string originalExtra = File.ReadAllText(extra);
string originalRule = File.ReadAllText(rules);
File.WriteAllText(rules, originalRule.Replace("=> 3", "=> 4"));
File.WriteAllText(extra, originalExtra.Replace("return 7", "return 9"));
Expect(3, 3, "Later");
File.WriteAllText(extra, originalExtra.Replace("return 8", "return 9"));
Expect(3, 3, "Items");
File.WriteAllText(extra, originalExtra.Replace("return 7", "return Missing"));
Expect(-1, 3, "CS0103");
File.WriteAllText(extra, originalExtra.Replace("return 7", "return ("));
Expect(-1, 3, "CS1525");
File.Delete(extra);
Expect(3, 3, "Source removed: Extras.cs");
File.WriteAllText(extra, originalExtra);
var added = Path.Combine(folder, "Rules/Added.cs");
File.WriteAllText(added, "public sealed class Added { }");
Expect(3, 3, "Source added: Added.cs");
File.Delete(added);
var project = Path.Combine(folder, "Rules/Rules.csproj");
string projectText = File.ReadAllText(project);
File.AppendAllText(project, "\n");
Expect(3, 3, "Project changed: Rules.csproj");
File.WriteAllText(project, projectText);
Expect(0, 4);
Expect(2, 4);

File.WriteAllText(rules, originalRule.Replace("Bonus()", "Bonus(int value)"));
Expect(3, 4, "only existing method bodies");
update = slot => single.Update(entry, slot);
Expect(-1, 4, "no longer matches");
update = slot => single.Update(legacy, slot);
File.WriteAllText(rules, originalRule.Replace("=> 3;", "{ System.Func<int> f = () => 5; return f(); }"));
Expect(3, 4, "lambda");
File.WriteAllText(rules, originalRule.Replace("=> 3", "=> 5"));
Expect(0, 5);
Console.WriteLine("PASS  single-DLL method updates, full-build classification, diagnostic refusal and recovery.");
