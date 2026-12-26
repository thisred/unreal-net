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
    public string? LibraryModule { get; init; }
    public NativeMember? Frame { get; init; }
}
internal sealed record Signal(string Owner, string Name);
internal sealed record Widget(string Name, string Type);
internal sealed record NativeParameter(string Name, string Type, string? Direction);
internal sealed record NativeEvent(string Module, string Owner, string Name, string Signature, bool Component);
internal sealed record NativeHook(string Module, string Owner, NativeMember Function, string Kind, bool Const);
internal sealed record NativeBase(string Module, string Name, string Header, bool Actor, string[] Reserved, string? Plugin);
internal sealed record NativeLibrary(string Module, string Name, string Path, NativeMember[] Functions, bool AsyncFactory = false);
internal sealed record NativeMember(string Name, string Type, bool? Writable, NativeParameter[]? Parameters);
internal sealed record NativeClass(string Module, string Name, string Path, bool Actor, string? Parent, NativeMember[] Members);
internal sealed record ValueTypeInfo(string Descriptor, NativeParameter[]? Fields, EnumValue[]? Values,
        [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingDefault)] bool Flags = false);
internal sealed record Surface(Method[] Methods, Signal[] Events, Widget[] Widgets, EnumDefinition[] Enums,
    ComponentDefinition[] Components, ComponentProperty[]? Properties = null, bool AutomaticComponents = false,
    NativeClass[]? NativeClasses = null, FrameBinding[]? FrameCalls = null, ValueTypeInfo[]? ValueTypes = null, NativeEvent[]? NativeEvents = null,
    NativeLibrary[]? Libraries = null, NativeBase[]? NativeBases = null, NativeHook[]? NativeHooks = null,
    ApiInventory? Inventory = null);

internal static class Program
{
    public static int Main(string[] args)
    {
        try
        {
            if (args is [_, "--blueprints", _] or [_, "--blueprints", _, "--snapshot"])
            {
                BlueprintEmitter.Generate(Path.GetFullPath(args[0]), args[2], args.Length == 4);
                return 0;
            }
            if (args is not ([_] or [_, "--standalone", _]))
            {
                throw new InvalidDataException("Usage: Orbit.Generator <project-root> [--standalone <sdk-root> | --blueprints <scan> [--snapshot]]");
            }
            Generate(Path.GetFullPath(args[0]), args.Length == 3 ? Path.GetFullPath(args[2]) : null);
            return 0;
        }
        catch (Exception ex) when (ex is InvalidDataException or JsonException or IOException or UnauthorizedAccessException)
        {
            Console.Error.WriteLine(ex.Message);
            return 1;
        }
    }

    private static void Generate(string root, string? sdk)
    {
        bool standalone = sdk != null;
        var options = new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase, AllowDuplicateProperties = false };
        var all = JsonSerializer.Deserialize<Surface>(
            File.ReadAllText(Path.Combine(root, "Intermediate/Bindings/surface.json")), options)
            ?? throw new InvalidDataException("Missing UHT surface. Run Export-Uht.ps1.");
        string projectApi = Path.Combine(root, "Managed/Api.json");
        bool customApi = standalone && File.Exists(projectApi);
        if (all.AutomaticComponents != (standalone && !customApi))
            throw new InvalidDataException("Component discovery mode changed. Run Export-Uht.ps1 again.");
        string apiPath = customApi ? projectApi : Path.Combine(sdk ?? root, "Tools/Generator/Api.json");
        var api = JsonSerializer.Deserialize<Dictionary<string, string[]>>(File.ReadAllText(apiPath), options)
            ?? throw new InvalidDataException($"Missing API specification in {apiPath}.");
        if (api.Values.Any(names => names == null))
        {
            throw new InvalidDataException($"Each API entry must be an array in {apiPath}.");
        }
        api.Remove("$auto", out var auto);
        api.Remove("$properties", out var requestedProperties);
        var componentTypes = ComponentCatalog.Order(all.Components ??
            throw new InvalidDataException("Missing UE component metadata. Run Export-Uht.ps1."));
        if (standalone)
        {
            // FindComponent<T> and AttachTo are handwritten helpers and must survive a reduced project API.
            RequireMethod(api, auto, "UActorComponent", "GetOwner");
            RequireMethod(api, auto, "USceneComponent", "K2_AttachToComponent");
        }
        var selected = new List<Method>();
        foreach (var (owner, names) in api)
        {
            if (standalone && WorldPlanner.IsPanel(owner))
            {
                continue;
            }
            // An empty method list still requests a typed proxy, e.g. for a derived movement component.
            if (!WorldPlanner.IsPanel(owner) && owner is not ("AActor" or "UMaterialInstanceDynamic") &&
                !componentTypes.Any(c => c.Name == owner))
            {
                throw new InvalidDataException($"Missing component proxy {owner}. Run Export-Uht.ps1.");
            }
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
        var properties = ComponentProperty.Select(all.AutomaticComponents ? null : requestedProperties ?? [],
            all.Properties ?? [], componentTypes);
        var plan = WorldPlanner.Create(all.Methods, selected.Where(m => !WorldPlanner.IsPanel(m.Owner)), auto ?? [],
            enums, componentTypes, properties, all.AutomaticComponents);
        var world = plan.Bindings;
        var model = all with
        {
            Methods = selected.Where(m => WorldPlanner.IsPanel(m.Owner)).ToArray(),
            NativeClasses = all.AutomaticComponents ? all.NativeClasses?.OrderBy(c => c.Path, StringComparer.Ordinal).ToArray() : null,
            FrameCalls = plan.FrameCalls,
            Enums = enums.UsedBy(world),
            Components = componentTypes
        };
        int actors = world.Count(m => m.Method.Owner == "AActor");
        int materials = world.Count(m => m.Method.Owner == "UMaterialInstanceDynamic");
        int propertyCount = world.Count(m => m.Property != null);
        int libraryCalls = world.Count(m => m.Method.LibraryModule != null);
        int components = world.Length - actors - materials - propertyCount - libraryCalls;
        if (actors == 0 || components == 0)
        {
            throw new InvalidDataException("The world requires AActor and USceneComponent methods.");
        }
        if (standalone)
        {
            if (model.Widgets.Length != 0 || model.Events.Length != 0 || model.Methods.Length != 0)
            {
                throw new InvalidDataException("Expected a world-only surface. Run Export-Uht.ps1 with -Standalone.");
            }
        }
        else if (model.Widgets.Length == 0 || model.Widgets.Any(w => !api.ContainsKey(w.Type))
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
            world = world.Select(b => new { signature = b.Property ?? Signature(b.Method), b.Code.Parameters }),
            ActorEmitter.Adapters,
            ActorEmitter.TrailingAdapters
        });
        if (model.NativeClasses is { Length: > 0 }) specification += "\n" + JsonSerializer.Serialize(model.NativeClasses);
        if (plan.FrameCalls.Length != 0) specification += "\n" + JsonSerializer.Serialize(plan.FrameCalls);
        if (model.NativeHooks is { Length: > 0 }) specification += "\n" + JsonSerializer.Serialize(model.NativeHooks);
        if (model.NativeBases is { Length: > 0 }) specification += "\n" + JsonSerializer.Serialize(model.NativeBases);
        if (model.Libraries is { Length: > 0 }) specification += "\n" + JsonSerializer.Serialize(model.Libraries);
        if (model.NativeEvents is { Length: > 0 }) specification += "\n" + JsonSerializer.Serialize(model.NativeEvents);
        if (model.ValueTypes is { Length: > 0 }) specification += "\n" + JsonSerializer.Serialize(model.ValueTypes);
        string protocol = standalone ? "orbit-v9/world/" : "orbit-v9/";
        byte[] digest = SHA256.HashData(Encoding.UTF8.GetBytes(protocol + specification));
        string schema = Convert.ToHexString(digest.AsSpan(0, 8));
        string native = NativeEmitter.Generate(model, world, schema);
        var proxies = new List<CoverageRow>();
        string managed = ManagedEmitter.Generate(model, world, schema, proxies);
        Save(root, "Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitGenerated.inl", native);
        Save(root, standalone ? "Intermediate/Bindings/OrbitBindings.g.cs" : "Managed/Bindings/OrbitBindings.g.cs", managed);
        if (!standalone)
        {
            Save(root, "iOS/Probe/OrbitTable.inc", NativeEmitter.GenerateProbeTable(model, schema));
        }
        CoverageReport.Write(root, schema, plan.Coverage, proxies, model);
        Console.WriteLine($"Orbit {schema} | {model.Methods.Length} UMG calls | {actors} actor calls | " +
            $"{components} component calls | " + (propertyCount == 0 ? "" : $"{propertyCount} component properties | ") +
            (libraryCalls == 0 ? "" : $"{libraryCalls} library calls | ") +
            $"{materials} material calls | {ActorEmitter.Adapters.Length + ActorEmitter.TrailingAdapters.Length} world adapters | " +
            $"{model.Events.Length} events | {model.Widgets.Length} widgets");
    }

    private static void RequireMethod(Dictionary<string, string[]> api, string[]? automatic, string owner, string name)
    {
        var methods = api.GetValueOrDefault(owner) ?? [];
        if (automatic?.Contains(owner) != true && !methods.Contains(name))
        {
            api[owner] = [.. methods, name];
        }
    }

    private static object Signature(Method method)
    {
        if (method.LibraryModule != null)
            return new { method.Owner, method.Name, method.Result, method.Args, method.LibraryModule };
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
