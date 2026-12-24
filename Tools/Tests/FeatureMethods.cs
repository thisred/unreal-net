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
var excluded = Path.Combine(folder, "Entry/ExcludedProbe.cs");
File.WriteAllText(excluded, "internal static class Hidden { public static int Read() => 3; }");
Expect(-1, 23, "Source added: ExcludedProbe.cs");
File.Delete(excluded);
File.WriteAllText(player, "public sealed class Player { private int BasePoints() => 22; public int Score() => BasePoints() + Rules.Bonus(); }");
Expect(0, 25);
File.WriteAllText(player, "public sealed class Player { public int Score(int x) => x; }");
Expect(-1, 25, "only existing method bodies");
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

// Insert on both sides of the original method. The delegate created from generation zero
// must keep dispatching to Bonus throughout all updates, including newly introduced types.
const string first = """
    public static class Rules
    {
        private static int Offset() => 1;
        public static int Bonus() => Scale(Offset()) + Counter.Points();
        private static int Scale(int x) => x * 3;
    }
    internal static class Counter
    {
        public static int Points() => 4;
    }
    """;
File.WriteAllText(rules, first);
Expect(0, 7);
Expect(2, 7);
string second = first.Replace("=> 4;", "=> 5;").Replace("=> 1;", "=> 2;");
File.WriteAllText(rules, second);
Expect(0, 11);

// The caller text is unchanged. Adding an optional parameter still needs to relink Bonus.
string third = second.Replace("Scale(int x) => x * 3", "Scale(int x, int y = 4) => x * y");
File.WriteAllText(rules, third);
Expect(0, 13);
File.WriteAllText(rules, second);
Expect(3, 13, "only existing method bodies");
string fourth = third.Replace("int y = 4) => x * y", "long y = 6) => (int)(x * y)");
File.WriteAllText(rules, fourth);
Expect(0, 17);
File.WriteAllText(rules, fourth.Replace("x * y", "x + y"));
Expect(0, 13);

// Neither compile errors nor a rejected declaration may register a new file in the baseline.
File.WriteAllText(added, "internal sealed class Added { public int Read() => Missing; }");
Expect(-1, 13, "CS0103");
File.WriteAllText(added, "internal sealed class Added { public int Read() => 10; }");
string fifth = fourth.Replace("Counter.Points()", "new Added().Read()");
File.WriteAllText(rules, fifth.Replace("int Offset", "int Invalid(int x) => x; public static int Offset"));
Expect(3, 13, "only existing method bodies");
File.WriteAllText(rules, fifth);
Expect(0, 22);
File.WriteAllText(added, "internal sealed class Added { public int Read() => More(); private int More() => 12; }");
Expect(0, 24);
Expect(2, 24);
Console.WriteLine("PASS  method and helper type insertion, signature redirection, later generations and recovery.");

// Delegate conversions, named callbacks and real overloads cannot be
// redirected safely. Reject the complete batch, even if another method is independently valid.
string capture = fifth.Replace("=> Scale(Offset()) + new Added().Read();",
    "{ System.Func<int> f = Offset; return f() + Scale(2) + new Added().Read(); }");
File.WriteAllText(rules, capture);
Expect(0, 26);
File.WriteAllText(rules, fifth.Replace("Offset() => 2", "Offset(int n = 1) => n"));
Expect(3, 26, "not exclusively called");
File.WriteAllText(rules, capture.Replace("private static int Offset()", "[System.Obsolete] private static int Offset()"));
Expect(3, 26, "only existing method bodies");
File.WriteAllText(rules, capture.Replace("private static int Offset()",
    "public static int Scale() => 3; private static int Offset()"));
Expect(3, 26, "only existing method bodies");
File.WriteAllText(rules, capture.Replace("=> 2;", "=> 3;"));
Expect(0, 27);
Console.WriteLine("PASS  escaped delegates, attributed helpers and overload collisions preserve the live baseline.");

// Calls in untouched partial declarations must be updated too. Avoid shadowing existing
// bindings, changing the inheritance contract, or picking up a second project's sources.
score = legacy.GetType("Shared", true)!.GetMethod("Read")!.CreateDelegate<Func<int>>();
var peer = Path.Combine(folder, "Rules/Peer.cs");
string baseline = File.ReadAllText(peer);
string redirected = baseline.Replace("int x) => x + 2", "int x, int y = 6) => x + y");
File.WriteAllText(peer, redirected);
Expect(0, 19);
File.WriteAllText(peer, redirected.Replace("Parent { }", "Parent { public int ExistingChild() => 4; }"));
Expect(3, 19, "only existing method bodies");
File.WriteAllText(peer, redirected.Replace("Parent { }", "Parent { public virtual int Compute() => 4; }"));
Expect(3, 19, "only existing method bodies");
File.WriteAllText(peer, redirected.Replace("Parent { }", "Parent { public int Value() => 99; }"));
Expect(3, 19, "changes an existing binding");
File.WriteAllText(peer, redirected.Replace("int y = 6) => x + y", "long y = 3) => (int)(x + y)")
    .Replace("Parent { }", "Parent { public string Member() => \"Helper\"; }"));
Expect(3, 19, "Possible reflection reference");
File.WriteAllText(peer, redirected.Replace("=> x + y", "=> x * y"));
var nested = Directory.CreateDirectory(Path.Combine(folder, "Rules/Nested")).FullName;
File.WriteAllText(Path.Combine(nested, "Nested.csproj"), "<Project Sdk=\"Microsoft.NET.Sdk\" />");
var nestedSource = Path.Combine(nested, "Nested.cs");
File.WriteAllText(nestedSource, "internal static class Nested { public static int Run() => 9; }");
Expect(3, 19, "Project inclusion is uncertain");
File.Delete(nestedSource);
Expect(0, 28);
Expect(2, 28);
Console.WriteLine("PASS  cross-file redirection, unchanged bindings, inheritance, reflection and source inclusion guards.");
