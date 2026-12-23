using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace Orbit.Generator;

internal sealed record Method(string Owner, string Name, string Result, string[] Args)
{
    internal string Key
    {
        get { return Owner + "." + Name; }
    }
    public string[]? ParameterNames { get; init; }
    public bool BlueprintCallable { get; init; }
    public bool InternalOnly { get; init; }
    public bool Deprecated { get; init; }
    public bool Networked { get; init; }
    public bool Exposed { get; init; }
}
internal sealed record Signal(string Owner, string Name);
internal sealed record Widget(string Name, string Type);
internal sealed record Surface(Method[] Methods, Signal[] Events, Widget[] Widgets, EnumDefinition[] Enums,
    ComponentDefinition[] Components);

internal static class Program
{
    public static int Main(string[] args)
    {
        try
        {
            Generate(Path.GetFullPath(args.Single()));
            return 0;
        }
        catch (Exception ex) when (ex is InvalidDataException or JsonException or IOException)
        {
            Console.Error.WriteLine(ex.Message);
            return 1;
        }
    }

    private static void Generate(string root)
    {
        var options = new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase };
        var all = JsonSerializer.Deserialize<Surface>(
            File.ReadAllText(Path.Combine(root, "Intermediate/Bindings/surface.json")), options)!;
        var api = JsonSerializer.Deserialize<Dictionary<string, string[]>>(
            File.ReadAllText(Path.Combine(root, "Tools/Generator/Api.json")))!;
        api.Remove("$auto", out var auto);
        var selected = new List<Method>();
        foreach (var (owner, names) in api)
        {
            foreach (var name in names)
            {
                var matches = all.Methods.Where(m => m.Owner == owner && m.Name == name).ToArray();
                if (matches.Length != 1 || selected.Contains(matches[0]))
                {
                    throw new InvalidDataException($"Missing, ambiguous or repeated member {owner}.{name}.");
                }
                selected.Add(matches[0]);
            }
        }

        var enums = new EnumCatalog(all.Enums ?? throw new InvalidDataException("Missing UE enum metadata. Run Export-Uht.ps1."));
        var componentTypes = ComponentCatalog.Order(all.Components ??
            throw new InvalidDataException("Missing UE component metadata. Run Export-Uht.ps1."));
        var plan = WorldPlanner.Create(all.Methods, selected.Where(WorldPlanner.IsWorld), auto ?? [], enums, componentTypes);
        var world = plan.Bindings;
        var model = all with
        {
            Methods = selected.Where(m => !WorldPlanner.IsWorld(m)).ToArray(),
            Enums = enums.UsedBy(world),
            Components = componentTypes
        };
        int actors = world.Count(m => m.Method.Owner == "AActor");
        int materials = world.Count(m => m.Method.Owner == "UMaterialInstanceDynamic");
        int components = world.Length - actors - materials;
        if (actors == 0 || components == 0)
        {
            throw new InvalidDataException("The world requires AActor and USceneComponent methods.");
        }
        if (model.Widgets.Length == 0 || model.Widgets.Any(w => !api.ContainsKey(w.Type))
            || model.Widgets.DistinctBy(w => w.Name).Count() != model.Widgets.Length
            || !model.Events.Contains(new Signal("UButton", "OnClicked"))
            || model.Events.Any(e => e.Owner != "UButton"))
        {
            throw new InvalidDataException("The panel requires supported widget types and UButton.OnClicked.");
        }

        // Bump the protocol when a transport convention changes without changing the UHT signature.
        string specification = JsonSerializer.Serialize(new
        {
            ui = model.Methods.Select(Signature),
            model.Events,
            model.Widgets,
            model.Enums,
            model.Components,
            world = world.Select(b => new { signature = Signature(b.Method), b.Code.Parameters }),
            ActorEmitter.Adapters
        });
        byte[] digest = SHA256.HashData(Encoding.UTF8.GetBytes("orbit-v8/" + specification));
        string schema = Convert.ToHexString(digest.AsSpan(0, 8));
        string native = NativeEmitter.Generate(model, world, schema);
        string managed = ManagedEmitter.Generate(model, world, schema);
        Save(root, "Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitGenerated.inl", native);
        Save(root, "Managed/Bindings/OrbitBindings.g.cs", managed);
        Save(root, "iOS/Probe/OrbitTable.inc", NativeEmitter.GenerateProbeTable(model, schema));
        CoverageReport.Write(root, schema, plan.Coverage);
        Console.WriteLine($"Orbit {schema} | {model.Methods.Length} UMG calls | {actors} actor calls | " +
            $"{components} component calls | {materials} material calls | {ActorEmitter.Adapters.Length} world adapters | " +
            $"{model.Events.Length} events | {model.Widgets.Length} widgets");
    }

    private static object Signature(Method method)
    {
        return new { method.Owner, method.Name, method.Result, method.Args };
    }

    private static void Save(string root, string path, string value)
    {
        var file = Path.Combine(root, path);
        string output = "// <auto-generated/>\n" + value.ReplaceLineEndings("\n").TrimEnd() + "\n";
        if (!File.Exists(file) || File.ReadAllText(file) != output)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            File.WriteAllText(file, output);
        }
    }
}
