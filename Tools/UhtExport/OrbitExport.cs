using System.Globalization;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace Orbit.Tools;

[UnrealHeaderTool]
public static partial class OrbitExport
{
    private sealed record Method(string Owner, string Name, string Result, string[] Args,
        string[]? ParameterNames = null, bool? BlueprintCallable = null, bool? InternalOnly = null,
        bool? Deprecated = null, bool? Networked = null, bool? Exposed = null, string? LibraryModule = null,
        NativeMember? Frame = null);
    private sealed record Event(string Owner, string Name);
    private sealed record Widget(string Name, string Type);
    private sealed record EnumValue(string Name, int Value);
    private sealed record EnumDefinition(string Type, EnumValue[] Values);
    private sealed record Component(string Name, string Parent, string? Header = null,
        string? Module = null, bool? RuntimeSpawnable = null);
    private sealed record ComponentProperty(string Owner, string Name, string Type, bool Writable, double? Min, double? Max);
    private sealed record NativeParameter(string Name, string Type, string? Direction);
    private sealed record NativeEvent(string Module, string Owner, string Name, string Signature, bool Component);
    private sealed record NativeHook(string Module, string Owner, NativeMember Function, string Kind, bool Const);
    private sealed record NativeBase(string Module, string Name, string Header, bool Actor, string[] Reserved, string? Plugin);
    private sealed record NativeLibrary(string Module, string Name, string Path, NativeMember[] Functions, bool AsyncFactory = false);
    private sealed record NativeMember(string Name, string Type, bool? Writable = null, NativeParameter[]? Parameters = null);
    private sealed record NativeClass(string Module, string Name, string Path, bool Actor, string? Parent, NativeMember[] Members);
    private sealed record ValueTypeInfo(string Descriptor, NativeParameter[]? Fields, EnumValue[]? Values,
        [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingDefault)] bool Flags = false);

    private static readonly string[] WidgetClasses = ["UButton", "UProgressBar", "UTextBlock"];
    private static readonly string[] WorldClasses =
    [
        "AActor", "UActorComponent", "USceneComponent", "UPrimitiveComponent", "UBoxComponent", "UCameraComponent",
        "UStaticMeshComponent", "UPhysicsHandleComponent", "UMaterialInstanceDynamic"
    ];
    private static readonly string[] ComponentLeaves =
        ["UStaticMeshComponent", "UChildActorComponent", "UCameraComponent", "UBoxComponent", "UPhysicsHandleComponent"];

    [UhtExporter(Name = "OrbitSurface", ModuleName = "OrbitBridge", Description = "Export world bindings, component hierarchy and optional UMG bindings")]
    public static void Export(IUhtExportFactory factory)
    {
        UhtSession session = factory.Session;
        bool standalone = Environment.GetEnvironmentVariable("ORBIT_UHT_STANDALONE") == "1";
        string root = session.ProjectDirectory ?? throw new InvalidOperationException("UHT requires a .uproject file.");
        bool automatic = standalone && !File.Exists(Path.Combine(root, "Managed", "Api.json"));
        var methods = new List<Method>();
        var events = new List<Event>();
        Widget[] widgets = standalone ? [] : ReadPanel(session, methods, events);

        var enums = new HashSet<UhtEnum>();
        var componentRoot = FindClass(session, "Engine", "UActorComponent");
        var (additional, properties) = automatic
            ? DiscoverComponentApi(session, componentRoot)
            : ReadComponentApi(session, componentRoot);
        var components = ReadComponents(session, componentRoot, additional).ToArray();
        var references = automatic ? new ReferenceCatalog(session, componentRoot, components) : null;
        foreach (string owner in WorldClasses)
            methods.AddRange(ReadFunctions(FindClass(session, "Engine", owner), enums, references: references));
        foreach (var owner in additional)
        {
            methods.AddRange(ReadFunctions(owner, enums, includeInlineParameters: true,
                reflected: owner.HeaderFile.Module.ShortName != "Engine", references: references));
        }

        NativeClass[]? nativeClasses = null;
        if (automatic)
        {
            var libraryRoot = FindClass(session, "Engine", "UBlueprintFunctionLibrary");
            nativeClasses = DiscoverNativeClasses(session, componentRoot, libraryRoot, references!);
            foreach (var owner in session.Modules.Where(m => IsRuntimeModule(m) && m.Module.ModuleType == UHTModuleType.GameRuntime)
                .SelectMany(m => m.Headers).Where(h => h.HeaderFileType is UhtHeaderFileType.Public or UhtHeaderFileType.Classes)
                .SelectMany(h => h.Children).OfType<UhtClass>())
            {
                if (owner.DefineScope == UhtDefineScope.None && owner.IsChildOf(libraryRoot) &&
                    !owner.ClassFlags.HasFlag(EClassFlags.Deprecated) && owner.SourceName == "U" + owner.EngineName)
                    methods.AddRange(ReadFunctions(owner, enums, reflected: true, library: true));
            }
        }

        var surface = new
        {
            methods = methods.OrderBy(m => m.Owner, StringComparer.Ordinal).ThenBy(m => m.Name, StringComparer.Ordinal),
            events = events.OrderBy(e => e.Owner, StringComparer.Ordinal).ThenBy(e => e.Name, StringComparer.Ordinal),
            widgets,
            enums = ReadEnums(enums),
            components,
            properties,
            nativeClasses,
            inventory = automatic ? Inventory(session, componentRoot, components) : null,
            nativeHooks = references?.Hooks.OrderBy(h => h.Module, StringComparer.Ordinal).ThenBy(h => h.Owner, StringComparer.Ordinal)
                .ThenBy(h => h.Function.Name, StringComparer.Ordinal),
            nativeBases = references?.Bases.OrderBy(t => t.Module, StringComparer.Ordinal).ThenBy(t => t.Name, StringComparer.Ordinal),
            libraries = references?.Libraries.OrderBy(l => l.Path, StringComparer.Ordinal),
            nativeEvents = references?.Events.OrderBy(e => e.Module, StringComparer.Ordinal)
                .ThenBy(e => e.Owner, StringComparer.Ordinal).ThenBy(e => e.Name, StringComparer.Ordinal),
            valueTypes = references?.Values.Values.OrderBy(t => t.Descriptor, StringComparer.Ordinal),
            automaticComponents = automatic ? true : (bool?)null
        };
        var options = new JsonSerializerOptions
        {
            PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
            DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
            WriteIndented = true
        };
        string run = Environment.GetEnvironmentVariable("ORBIT_UHT_RUN") ?? throw new InvalidOperationException("Use Export-Uht.ps1.");
        string output = Path.Combine(root, "Intermediate", "Bindings", $"surface.{Guid.ParseExact(run, "N"):N}.json");
        File.WriteAllText(output, JsonSerializer.Serialize(surface, options) + "\n");
    }

    private static Widget[] ReadPanel(UhtSession session, List<Method> methods, List<Event> events)
    {
        foreach (string owner in WidgetClasses.Append("UWidget"))
        {
            UhtClass widget = FindClass(session, "UMG", owner);
            methods.AddRange(ReadMethods(widget));
            foreach (UhtMulticastDelegateProperty signal in widget.Children.OfType<UhtMulticastDelegateProperty>())
            {
                if (signal.DefineScope == UhtDefineScope.None && signal.Function.Children.Count == 0 &&
                    signal.PropertyFlags.HasFlag(EPropertyFlags.BlueprintAssignable) &&
                    signal.PropertyExportFlags.HasFlag(UhtPropertyExportFlags.Public))
                {
                    events.Add(new Event(owner, signal.SourceName));
                }
            }
        }

        var widgets = ReadWidgets(FindClass(session, "Orbit", "UOrbitPanel")).ToArray();
        if (widgets.Length == 0)
        {
            throw new InvalidOperationException("UOrbitPanel declares no UPROPERTY(meta=(OrbitBind)) fields.");
        }

        return widgets;
    }

    private static UhtClass FindClass(UhtSession session, string module, string name)
    {
        return session.Modules.Single(m => m.ShortName == module)
            .Headers.SelectMany(h => h.Children).OfType<UhtClass>()
            .SingleOrDefault(c => c.SourceName == name)
            ?? throw new UhtException($"UHT did not find {module}.{name}.");
    }

    private static Dictionary<string, string[]> ReadApi()
    {
        string path = Environment.GetEnvironmentVariable("ORBIT_UHT_API") ?? throw new UhtException("Use Export-Uht.ps1.");
        var api = new Dictionary<string, string[]>(StringComparer.Ordinal);
        try
        {
            using var source = JsonDocument.Parse(File.ReadAllText(path));
            if (source.RootElement.ValueKind != JsonValueKind.Object)
                throw new UhtException($"Expected an API object in {path}.");
            foreach (var entry in source.RootElement.EnumerateObject())
            {
                var values = entry.Value.Deserialize<string[]>() ?? throw new UhtException($"Expected an array for {entry.Name} in {path}.");
                if (!api.TryAdd(entry.Name, values))
                    throw new UhtException($"Duplicate API entry '{entry.Name}' in {path}.");
            }
        }
        catch (JsonException ex)
        {
            throw new UhtException($"Invalid API specification in {path}: {ex.Message}");
        }
        return api;
    }

    // Discover the same surface before and after a game edit. IDE completion and hot reload
    // must not depend on which members happened to be used by the first game DLL.
    private static (UhtClass[] Additional, ComponentProperty[]? Properties) DiscoverComponentApi(UhtSession session, UhtClass root)
    {
        var supported = new Dictionary<UhtClass, bool>();
        var classes = session.Modules.Where(IsRuntimeModule).SelectMany(m => m.Headers)
            .SelectMany(h => h.Children).OfType<UhtClass>()
            .Where(c => c.IsChildOf(root) && CanBind(c))
            .OrderBy(c => c.SourceName, StringComparer.Ordinal).ToArray();
        var additional = classes.Where(c => !WorldClasses.Contains(c.SourceName)).ToArray();
        var properties = classes.SelectMany(c => c.Children.OfType<UhtProperty>()
                .Where(p => Regex.IsMatch(p.SourceName, @"\A[A-Za-z][A-Za-z0-9_]*\z"))
                .Select(p => ReadComponentProperty(c, p, required: false)))
            .OfType<ComponentProperty>().OrderBy(p => p.Owner, StringComparer.Ordinal)
            .ThenBy(p => p.Name, StringComparer.Ordinal).ToArray();
        return (additional, properties);

        bool CanBind(UhtClass type)
        {
            if (supported.TryGetValue(type, out bool result)) return result;
            // C++ class annotations can be absent from reflection flags (e.g. the experimental
            // instanced skinned mesh in 5.7, whose public header also fails MSVC C3837).
            string annotation = @"\b(?:class\s+)?UE_(?:DEPRECATED|EXPERIMENTAL)\([^\r\n]+\)\s+(?:class\s+)?(?:\w+_API\s+)?" +
                Regex.Escape(type.SourceName) + @"\b";
            return supported[type] = IsRuntimeModule(type.HeaderFile.Module) &&
                type.DefineScope == UhtDefineScope.None && ComponentHeader(type) != null &&
                type.SourceName == "U" + type.EngineName &&
                !Regex.IsMatch(type.HeaderFile.Data.Span, annotation, RegexOptions.CultureInvariant, TimeSpan.FromSeconds(1)) &&
                (type == root || type.SuperClass != null && CanBind(type.SuperClass));
        }
    }

    // Use the target's actual UHT manifest, including enabled plugins. Script proxies
    // generated by OrbitBridge itself are added separately, after the game is compiled.
    private static bool IsRuntimeModule(UhtModule module) => module.ShortName != "OrbitBridge" &&
        module.Module.ModuleType is UHTModuleType.EngineRuntime or UHTModuleType.GameRuntime;

    // Instance proxies use reflection, without pulling the game's or a plugin's headers into OrbitBridge.
    // Export only declared members. A generated C# base supplies the inherited surface once.
    // Keep only classes from this target. Component handles use their existing runtime kind
    // table. Actor and object views are emitted even if the type has no callable members.
    private sealed class ReferenceCatalog(UhtSession session, UhtClass componentRoot, Component[] components)
    {
        private readonly Dictionary<UhtClass, bool> _runtime = [];
        private readonly UhtClass _actor = FindClass(session, "Engine", "AActor");
        private readonly HashSet<string> _components = components.Select(c => (c.Module ?? "Engine") + "." + c.Name).ToHashSet();
        internal readonly HashSet<UhtClass> Used = [];
        internal readonly List<NativeEvent> Events = [];
        internal readonly List<NativeLibrary> Libraries = [];
        internal readonly List<NativeBase> Bases = [];
        internal readonly List<NativeHook> Hooks = [];
        internal readonly Dictionary<string, ValueTypeInfo> Values = new(StringComparer.Ordinal);
        private readonly HashSet<UhtType> _visiting = [];
        private readonly HashSet<UhtType> _unsupported = [];

        internal string? Value(UhtType type)
        {
            string key = (type is UhtEnum ? "enum:" : "struct:") + type.Package.SourceName + "." + type.EngineName;
            if (Values.ContainsKey(key)) return key;
            if (_unsupported.Contains(type) || _visiting.Count >= 12 || !_visiting.Add(type)) return null;
            try
            {
                var module = type.HeaderFile.Module;
                if (!IsRuntimeModule(module) || type.HeaderFile.HeaderFileType is not (UhtHeaderFileType.Public or UhtHeaderFileType.Classes) ||
                    type.DefineScope != UhtDefineScope.None || type.Deprecated || type.Package.SourceName != "/Script/" + module.ShortName ||
                    !ProxyIdentifier(module.ShortName) || !ProxyIdentifier(type.EngineName) || HasProxyAnnotation(type)) return null;
                if (type is UhtEnum e)
                {
                    bool flags = e.EnumFlags.HasFlag(EEnumFlags.Flags);
                    var values = ReadEnums([e], allowFlags: true).SingleOrDefault()?.Values;
                    if (values == null || values.Any(v => !ProxyIdentifier(v.Name) || v.Name == "value__" || v.Name == e.EngineName)) return null;
                    Values.Add(key, new(key, null, values, flags));
                    return key;
                }
                if (type is not UhtScriptStruct data || !data.MetaData.ContainsKey("BlueprintType") ||
                    data.SourceName != "F" + data.EngineName || data.SourceName is "FLatentActionInfo" or "FInstancedStruct") return null;
                var fields = new List<NativeParameter>();
                // Native record packets sort all inherited fields by name. Avoid flattening a
                // parent with special storage, a private header or an unsupported field.
                if (data.SuperScriptStruct is { } parent &&
                    !(parent.SourceName == "FTableRowBase" && parent.Package.SourceName == "/Script/Engine" &&
                        !parent.Children.OfType<UhtProperty>().Any()))
                {
                    if (Value(parent) is not { } inherited || Values[inherited].Fields is not { } baseFields ||
                        baseFields.Any(f => f.Name == data.SourceName)) return null;
                    fields.AddRange(baseFields);
                }
                foreach (var field in data.Children.OfType<UhtProperty>())
                {
                    if (!ProxyIdentifier(field.SourceName) || field.SourceName != field.EngineName ||
                        field.SourceName == data.SourceName || field.SourceName is "GetType" or "ToString" or "GetHashCode" or "Equals" ||
                        field.Deprecated || field.PropertyExportFlags != UhtPropertyExportFlags.Public ||
                        field.Getter != null || field.Setter != null || NativeType(field, this, nested: true) is not { } descriptor)
                        return null;
                    fields.Add(new(field.SourceName, descriptor, null));
                }
                if (fields.Count is 0 or > 128 ||
                    fields.Select(f => f.Name).Distinct(StringComparer.OrdinalIgnoreCase).Count() != fields.Count) return null;
                Values.Add(key, new(key, fields.OrderBy(f => f.Name, StringComparer.OrdinalIgnoreCase).ToArray(), null));
                return key;
            }
            finally
            {
                _visiting.Remove(type);
                if (!Values.ContainsKey(key)) _unsupported.Add(type);
            }
        }

        internal bool RuntimeClass(UhtClass type)
        {
            if (_runtime.TryGetValue(type, out bool supported)) return supported;
            return _runtime[type] = type.ClassType == UhtClassType.Class && type.DefineScope == UhtDefineScope.None &&
                !type.Deprecated && !type.ClassFlags.HasFlag(EClassFlags.Optional) &&
                !type.MetaData.ContainsKey("DeprecatedNode") && !HasProxyAnnotation(type) &&
                (type.SuperClass == null || RuntimeClass(type.SuperClass));
        }

        internal string? Reference(UhtClass type)
        {
            var module = type.HeaderFile.Module;
            if (!IsRuntimeModule(module) || type.HeaderFile.HeaderFileType is not (UhtHeaderFileType.Public or UhtHeaderFileType.Classes) ||
                (module.ScriptPackage.PackageFlags & (EPackageFlags.EditorOnly | EPackageFlags.Developer | EPackageFlags.UncookedOnly)) != 0 ||
                !ProxyIdentifier(module.ShortName) || !ProxyIdentifier(type.EngineName) ||
                type.Package.SourceName != "/Script/" + module.ShortName || !RuntimeClass(type)) return null;
            bool component = type.IsChildOf(componentRoot);
            bool actor = type.IsChildOf(_actor);
            if (type.SourceName != (actor ? "A" : "U") + type.EngineName ||
                (component && !_components.Contains(module.ShortName + "." + type.SourceName))) return null;
            if (!component) Used.Add(type);
            return (component ? "component:" : actor ? "actor:" : "object:") + type.Package.SourceName + "." + type.EngineName;
        }
    }

    private static NativeClass[] DiscoverNativeClasses(UhtSession session, UhtClass componentRoot, UhtClass libraryRoot,
        ReferenceCatalog references)
    {
        var actorRoot = FindClass(session, "Engine", "AActor");
        var asyncRoot = FindClass(session, "Engine", "UBlueprintAsyncActionBase");
        var classes = new Dictionary<UhtClass, NativeClass>();
        const EPackageFlags excluded = EPackageFlags.EditorOnly | EPackageFlags.Developer | EPackageFlags.UncookedOnly;
        foreach (var module in session.Modules.Where(IsRuntimeModule))
        {
            if ((module.ScriptPackage.PackageFlags & excluded) != 0 || !ProxyIdentifier(module.ShortName)) continue;
            foreach (var owner in module.Headers
                .Where(h => h.HeaderFileType is UhtHeaderFileType.Public or UhtHeaderFileType.Classes)
                .SelectMany(h => h.Children).OfType<UhtClass>())
            {
                if (owner.Package.SourceName != "/Script/" + module.ShortName || !ProxyIdentifier(owner.EngineName) ||
                    !references.RuntimeClass(owner)) continue;
                bool library = owner.IsChildOf(libraryRoot);
                bool component = owner.IsChildOf(componentRoot);
                if (component && references.Reference(owner) == null) continue;
                bool actor = owner.IsChildOf(actorRoot);
                if (owner.SourceName != (actor ? "A" : "U") + owner.EngineName) continue;
                if (!component && !library && DescribeBase(owner, actor) is { } root)
                {
                    references.Bases.Add(root);
                    DiscoverHooks(owner, references, false);
                }
                else if (module.ShortName == "Engine" && owner.SourceName is "AActor" or "UActorComponent" or "USceneComponent")
                    DiscoverHooks(owner, references, true);
                var members = new List<NativeMember>();
                var factories = owner.IsChildOf(asyncRoot) ? new List<NativeMember>() : null;
                foreach (var child in owner.Children)
                {
                    bool factory = factories != null && child is UhtFunction { ReturnProperty: UhtObjectProperty result } methodFactory &&
                        result.Class == owner && methodFactory.FunctionFlags.HasFlag(EFunctionFlags.Static);
                    if (child is not (UhtFunction or UhtProperty) || child.DefineScope != UhtDefineScope.None ||
                        child.Deprecated || !ProxyIdentifier(child.EngineName) || child.SourceName != child.EngineName ||
                        child.SourceName.EndsWith("_DEPRECATED", StringComparison.OrdinalIgnoreCase) ||
                        child.MetaData.ContainsKey("DeprecatedProperty") || child.MetaData.ContainsKey("DeprecatedFunction") ||
                        child.MetaData.ContainsKey("DeprecationMessage") || child.MetaData.ContainsKey("BlueprintPrivate") ||
                        child.MetaData.ContainsKey("BlueprintProtected") || (!factory && child.MetaData.ContainsKey("BlueprintInternalUseOnly")) ||
                        child.MetaData.ContainsKey("DevelopmentOnly") || child.MetaData.ContainsKey("CallInEditor") ||
                        child.MetaData.GetValueOrDefault("DisplayName").Contains("(Deprecated)", StringComparison.OrdinalIgnoreCase) ||
                        child.MetaData.GetValueOrDefault("Category").Split('|')[0].Equals("Editor", StringComparison.OrdinalIgnoreCase))
                        continue;
                    if (factory)
                    {
                        var method = (UhtFunction)child;
                        if (!HasProxyAnnotation(method) && method.SourceName != owner.SourceName &&
                            NativeFunction(method, references, library: true) is { } call &&
                            call.Parameters!.All(p => p.Direction == null && p.Type != "delegate"))
                            factories!.Add(call);
                        continue;
                    }
                    if (library)
                    {
                        if (child is UhtFunction method && NativeFunction(method, references, library: true) is { } call &&
                            !HasProxyAnnotation(method) && call.Name != owner.SourceName)
                            members.Add(call);
                        continue;
                    }
                    if (child is UhtMulticastDelegateProperty signal &&
                        signal.PropertyFlags.HasFlag(EPropertyFlags.BlueprintAssignable | EPropertyFlags.NativeAccessSpecifierPublic) &&
                        !signal.PropertyFlags.HasFlag(EPropertyFlags.BlueprintAuthorityOnly) && signal.ArrayDimensions == null &&
                        signal.PropertyExportFlags == UhtPropertyExportFlags.Public && !HasProxyAnnotation(signal))
                    {
                        references.Events.Add(new(module.ShortName, owner.SourceName, signal.EngineName,
                            signal.Function.SourceName, component));
                        if (!component) references.Used.Add(owner);
                    }
                    if (component) continue;
                    NativeMember? member = child switch
                    {
                        UhtFunction function => NativeFunction(function, references),
                        UhtProperty field => NativeField(field, references),
                        _ => null
                    };
                    if (member != null && !HasProxyAnnotation(child)) members.Add(member);
                }
                if (factories is { Count: > 0 })
                    references.Libraries.Add(new(module.ShortName, owner.SourceName, $"{owner.Package.SourceName}.{owner.EngineName}",
                        factories.OrderBy(m => m.Name, StringComparer.Ordinal).ToArray(), true));
                if (members.Count > 0 && library)
                    references.Libraries.Add(new(module.ShortName, owner.SourceName, $"{owner.Package.SourceName}.{owner.EngineName}",
                        members.OrderBy(m => m.Name, StringComparer.Ordinal).ToArray()));
                else if (members.Count > 0)
                    classes.Add(owner, new(module.ShortName, owner.SourceName, $"{owner.Package.SourceName}.{owner.EngineName}",
                        actor, null, members.OrderBy(m => m.Name, StringComparer.Ordinal).ToArray()));
            }
        }
        foreach (var type in references.Used)
            classes.TryAdd(type, new(type.HeaderFile.Module.ShortName, type.SourceName,
                $"{type.Package.SourceName}.{type.EngineName}", type.IsChildOf(actorRoot), null, []));
        return classes.Select(entry =>
        {
            for (var parent = entry.Key.SuperClass; parent != null; parent = parent.SuperClass)
                if (classes.TryGetValue(parent, out var ancestor) && ancestor.Actor == entry.Value.Actor)
                    return entry.Value with { Parent = ancestor.Path };
            return entry.Value;
        }).OrderBy(c => c.Path, StringComparer.Ordinal).ToArray();
    }

    // Only signatures whose reflected value and C++ parameter forms can both be reproduced.
    private static void DiscoverHooks(UhtClass owner, ReferenceCatalog references, bool root)
    {
        const EFunctionFlags skip = EFunctionFlags.Final | EFunctionFlags.Static | EFunctionFlags.Private |
            EFunctionFlags.NetFuncFlags | EFunctionFlags.Delegate | EFunctionFlags.MulticastDelegate |
            EFunctionFlags.EditorOnly | EFunctionFlags.UbergraphFunction | EFunctionFlags.BlueprintAuthorityOnly;
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        for (var type = owner; type != null && type.SourceName != "UObject"; type = type.SuperClass)
        {
            if (type != owner && (root || type.SourceName == "AActor")) break;
            foreach (var method in type.Children.OfType<UhtFunction>())
            {
                var flags = method.FunctionFlags;
                if ((flags & skip) != 0 || method.DefineScope != UhtDefineScope.None || method.Deprecated ||
                    method.MetaData.ContainsKey("Latent") || method.MetaData.ContainsKey("WorldContext") ||
                    method.MetaData.ContainsKey("DeprecatedFunction") || method.MetaData.ContainsKey("BlueprintInternalUseOnly") ||
                    method.FunctionExportFlags.HasFlag(UhtFunctionExportFlags.CustomThunk) ||
                    method.SourceName != method.EngineName || !ProxyIdentifier(method.SourceName)) continue;
                string? kind = flags.HasFlag(EFunctionFlags.BlueprintEvent)
                    ? (!flags.HasFlag(EFunctionFlags.Native) ? "Event" :
                        method.FunctionExportFlags.HasFlag(UhtFunctionExportFlags.ImplVirtual) &&
                        method.CppImplName == method.EngineName + "_Implementation" ? "NativeEvent" : null)
                    : flags.HasFlag(EFunctionFlags.Native | EFunctionFlags.BlueprintCallable) &&
                      method.FunctionExportFlags.HasFlag(UhtFunctionExportFlags.Virtual) ? "Virtual" : null;
                if (kind == null || !seen.Add(method.SourceName) || HasProxyAnnotation(method)) continue;
                string? result = method.ReturnProperty is { } value ? Pin(value) : "void";
                if (result == null || method.ReturnProperty is { } ret &&
                    (ret.PropertyFlags & (EPropertyFlags.ReferenceParm | EPropertyFlags.ConstParm)) != 0) continue;
                var args = new List<NativeParameter>();
                foreach (UhtProperty arg in method.ParameterProperties.Span)
                {
                    bool readOnly = arg.PropertyFlags.HasFlag(EPropertyFlags.ConstParm);
                    if (args.Count == 16 || Pin(arg) is not { } pin || !ProxyIdentifier(arg.SourceName) ||
                        (!readOnly && (arg.PropertyFlags & (EPropertyFlags.ReferenceParm | EPropertyFlags.OutParm)) != 0) ||
                        (readOnly && pin.EndsWith('*'))) break;
                    args.Add(new(arg.SourceName, pin, readOnly ? "const" : null));
                }
                if (args.Count != method.ParameterProperties.Length) continue;
                references.Hooks.Add(new(owner.HeaderFile.Module.ShortName, owner.SourceName,
                    new(method.EngineName, result, Parameters: args.ToArray()), kind, flags.HasFlag(EFunctionFlags.Const)));
            }
        }

        string? Pin(UhtProperty field)
        {
            if (field is UhtObjectPropertyBase and not UhtObjectProperty || field is UhtMapProperty or
                UhtSetProperty or UhtEnumProperty or UhtByteProperty ||
                field is UhtStructProperty info && info.ScriptStruct.SourceName is not ("FVector" or "FRotator" or "FTransform" or "FLinearColor" or "FGameplayTag"))
                return null;
            string? name = NativeType(field, references);
            return name is "int32" or "float" or "FString" or "bool" or "FName" or "FText" or "FVector" or
                "FRotator" or "FLinearColor" or "FTransform" or "AActor*" or "UObject*" or "FGameplayTag" or
                "TArray<int32>" ? name : null;
        }
    }

    // Deriving in OrbitBridge requires an exported class and a stable public include.
    // A project game module is downstream of the plugin and cannot be its parent dependency.
    private static NativeBase? DescribeBase(UhtClass owner, bool actor)
    {
        var module = owner.HeaderFile.Module;
        if (module.Module.ModuleType != UHTModuleType.EngineRuntime && !module.IsPlugin ||
            owner.ClassExportFlags.HasFlag(UhtClassExportFlags.Final) ||
            (owner.ClassFlags & (EClassFlags.Interface | EClassFlags.Deprecated)) != 0 ||
            owner.ClassWithin != null && owner.ClassWithin.SourceName != "UObject" ||
            owner.SourceName is "UObject" or "AActor" or "UClass" ||
            ComponentHeader(owner) is not { } header) return null;
        string? plugin = null;
        if (module.IsPlugin)
        {
            var source = new DirectoryInfo(module.Module.BaseDirectory);
            while (source != null && !source.Name.Equals("Source", StringComparison.OrdinalIgnoreCase))
                source = source.Parent;
            plugin = source?.Parent?.Name;
            if (plugin == null || !ProxyIdentifier(plugin) || !File.Exists(Path.Combine(source!.Parent!.FullName, plugin + ".uplugin")))
                return null;
        }
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        bool? blueprintBase = null;
        for (var current = owner; current != null && current.SourceName != "UObject"; current = current.SuperClass)
        {
            if (blueprintBase == null && current.MetaData.TryGetValue("IsBlueprintBase", out var allowed))
                blueprintBase = !string.Equals(allowed, "false", StringComparison.OrdinalIgnoreCase);
            if (blueprintBase == false) return null;
            if (current.SourceName is "UInterface" or "UField" or "UBlueprint" or "UPackage") return null;
            foreach (var member in current.Children)
                if (member is UhtProperty or UhtFunction && ProxyIdentifier(member.EngineName)) names.Add(member.EngineName);
        }
        return new(module.ShortName, owner.SourceName, header, actor, names.Order(StringComparer.Ordinal).ToArray(), plugin);
    }

    private static bool ProxyIdentifier(string name) => name.Length is > 0 and < 1024 &&
        (char.IsAsciiLetter(name[0]) || name[0] == '_') && name.All(c => char.IsAsciiLetterOrDigit(c) || c == '_');

    // UHT flags do not capture e.g. "class UE_DEPRECATED(...) MOD_API UExample".
    // Check before and after the reflection macro, stopping before the class or method body.
    private static bool HasProxyAnnotation(UhtType type, bool deprecatedOnly = false)
    {
        var source = type.HeaderFile.Data.Span;
        if (!source.Contains("UE_DEPRECATED", StringComparison.Ordinal) &&
            (deprecatedOnly || !source.Contains("UE_EXPERIMENTAL", StringComparison.Ordinal))) return false;
        int line = 0;
        bool prefix = false;
        foreach (var text in source.EnumerateLines())
        {
            if (++line < type.LineNumber - 2) continue;
            if (line < type.LineNumber)
            {
                var declaration = text.TrimStart();
                if (!declaration.IsEmpty)
                    prefix = declaration.StartsWith("UE_DEPRECATED") || !deprecatedOnly && declaration.StartsWith("UE_EXPERIMENTAL");
                continue;
            }
            int end = text.IndexOfAny('{', ';');
            var signature = end < 0 ? text : text[..end];
            if (prefix || signature.Contains("UE_DEPRECATED", StringComparison.Ordinal) ||
                !deprecatedOnly && signature.Contains("UE_EXPERIMENTAL", StringComparison.Ordinal)) return true;
            if (end >= 0) break;
        }
        return false;
    }

    private static NativeMember? NativeField(UhtProperty field, ReferenceCatalog references)
    {
        const EPropertyFlags visible = EPropertyFlags.BlueprintVisible | EPropertyFlags.NativeAccessSpecifierPublic;
        const EPropertyFlags readOnly = EPropertyFlags.BlueprintReadOnly | EPropertyFlags.EditConst |
            EPropertyFlags.EditFixedSize | EPropertyFlags.Net | EPropertyFlags.RepNotify | EPropertyFlags.InstancedReference;
        if (field.PropertyCategory != UhtPropertyCategory.Member || !field.PropertyFlags.HasFlag(visible) ||
            field.PropertyExportFlags != UhtPropertyExportFlags.Public || field.Getter != null || field.Setter != null ||
            field.MetaData.ContainsKey("BlueprintGetter") || field.MetaData.ContainsKey("BlueprintSetter") ||
            field.MetaData.ContainsKey("FieldNotify") || NativeType(field, references) is not { } kind) return null;
        return new(field.EngineName, kind, (field.PropertyFlags & readOnly) == 0);
    }

    private static NativeMember? NativeFunction(UhtFunction function, ReferenceCatalog references, bool library = false)
    {
        const EFunctionFlags required = EFunctionFlags.Public | EFunctionFlags.Native | EFunctionFlags.BlueprintCallable;
        const EFunctionFlags excluded = EFunctionFlags.NetFuncFlags | EFunctionFlags.NetRequest |
            EFunctionFlags.NetResponse | EFunctionFlags.BlueprintAuthorityOnly | EFunctionFlags.EditorOnly |
            EFunctionFlags.UbergraphFunction | EFunctionFlags.Delegate | EFunctionFlags.MulticastDelegate;
        if (!function.FunctionFlags.HasFlag(required) || (function.FunctionFlags & excluded) != 0 ||
            function.FunctionExportFlags.HasFlag(UhtFunctionExportFlags.CustomThunk) ||
            function.FunctionFlags.HasFlag(EFunctionFlags.Static) != library ||
            (!library && function.MetaData.ContainsKey("WorldContext")) ||
            function.MetaData.ContainsKey("CustomStructureParam") || function.MetaData.ContainsKey("ArrayParm") ||
            function.MetaData.ContainsKey("MapParam") || function.MetaData.ContainsKey("SetParam")) return null;
        string? latent = function.MetaData.TryGetValue("LatentInfo", out string? info) ? info : null;
        bool deferred = function.MetaData.ContainsKey("Latent");
        if (deferred != (latent != null) || deferred && (!library || function.ReturnProperty != null ||
            !ProxyIdentifier(latent!))) return null;
        string? context = function.MetaData.TryGetValue("WorldContext", out string? input) ? input : null;
        if (context != null && !ProxyIdentifier(context)) return null;
        string? result = function.ReturnProperty is UhtDelegateProperty { ArrayDimensions: null } ? "delegate" :
            function.ReturnProperty is { } value ? NativeType(value, references) : "void";
        if (result == null || function.ReturnProperty is { } ret &&
            (ret.PropertyFlags & (EPropertyFlags.ReferenceParm | EPropertyFlags.ConstParm)) != 0)
            return null;
        var args = new List<NativeParameter>();
        foreach (UhtProperty arg in function.ParameterProperties.Span)
        {
            // Only input values can survive the argument frame. UE resumes a distinct callback object per call.
            if (deferred && arg.SourceName == latent)
            {
                if (args.Count >= 16 || arg is not UhtStructProperty { ScriptStruct: { SourceName: "FLatentActionInfo",
                    Package.SourceName: "/Script/Engine" } } || arg.ArrayDimensions != null ||
                    (arg.PropertyFlags & (EPropertyFlags.ReferenceParm | EPropertyFlags.OutParm)) != 0) return null;
                args.Add(new(arg.SourceName, "latent:" + arg.SourceName, null));
                latent = null;
                continue;
            }
            string? parameter = arg is UhtDelegateProperty && arg.ArrayDimensions == null &&
                arg.DefineScope == UhtDefineScope.None && !arg.Deprecated ? "delegate" : NativeType(arg, references);
            if (args.Count >= 16 || parameter is not { } kind || !ProxyIdentifier(arg.SourceName) ||
                arg.SourceName.StartsWith("__orbit", StringComparison.Ordinal)) return null;
            string? direction = null;
            if (!arg.PropertyFlags.HasFlag(EPropertyFlags.ConstParm))
            {
                if (arg.PropertyFlags.HasFlag(EPropertyFlags.OutParm))
                    direction = arg.PropertyFlags.HasFlag(EPropertyFlags.ReferenceParm) ? "ref" : "out";
                else if (arg.PropertyFlags.HasFlag(EPropertyFlags.ReferenceParm))
                    return null;
            }
            if (deferred && (direction != null || kind == "delegate")) return null;
            if (context == arg.SourceName)
            {
                if (kind != "UObject*" || direction != null) return null;
                kind = "context:" + context;
                context = null;
            }
            args.Add(new(arg.SourceName, kind, direction));
        }
        return context == null && latent == null ? new(function.EngineName, result, Parameters: args.ToArray()) : null;
    }

    // Exact FProperty codecs supported by OrbitBlueprintProxy.cpp. Never widen a subclass pin to UObject.
    private static string? NativeType(UhtProperty field, ReferenceCatalog references, bool nested = false)
    {
        if (field.DefineScope != UhtDefineScope.None || field.ArrayDimensions != null ||
            (field.PropertyFlags & (EPropertyFlags.EditorOnly | EPropertyFlags.Deprecated)) != 0)
            return null;
        // A TInstancedStruct<T> only accepts a specific payload family. The generic
        // snapshot API deliberately does not erase template or BaseStruct constraints.
        if (field is UhtTemplateStructProperty || field.MetaData.ContainsKey("BaseStruct")) return null;
        // UhtClassProperty and UhtSoftObjectProperty use different storage and constraints.
        if (field is UhtClassProperty) return null;
        if (field is UhtEnumProperty enumProperty) return references.Value(enumProperty.Enum);
        if (field is UhtByteProperty { Enum: { } byteEnum }) return references.Value(byteEnum);
        if (field is UhtDoubleProperty) return "double";
        if (field is UhtByteProperty) return "uint8";
        if (field is UhtInt64Property) return "int64";
        if (field is UhtObjectProperty { CppForm: UhtObjectCppForm.NativeObject or UhtObjectCppForm.TObjectPtrObject } obj &&
            obj.Class.SourceName is not ("AActor" or "UObject"))
            return references.Reference(obj.Class);
        string? name = field switch
        {
            UhtBoolProperty => "bool", UhtIntProperty => "int32", UhtFloatProperty => "float",
            UhtStrProperty => "FString", UhtNameProperty => "FName", UhtTextProperty => "FText",
            UhtArrayProperty { ValueProperty: UhtIntProperty } => "TArray<int32>",
            UhtSetProperty { ValueProperty: UhtIntProperty } => "TSet<int32>",
            UhtMapProperty { KeyProperty: UhtIntProperty, ValueProperty: UhtIntProperty } => "TMap<int32,int32>",
            UhtStructProperty { ScriptStruct: { SourceName: "FVector" or "FRotator" or "FTransform" or "FLinearColor" or
                "FVector2D" or "FVector4" or "FQuat",
                Package.SourceName: "/Script/CoreUObject" } } math => math.ScriptStruct.SourceName,
            UhtStructProperty { ScriptStruct: { SourceName: "FInstancedStruct", Package.SourceName: "/Script/CoreUObject" } } => "FInstancedStruct",
            UhtStructProperty { ScriptStruct: { SourceName: "FGameplayTag", Package.SourceName: "/Script/GameplayTags" } } => "FGameplayTag",
            UhtStructProperty { ScriptStruct: { SourceName: "FGameplayTagContainer", Package.SourceName: "/Script/GameplayTags" } } => "FGameplayTagContainer",
            UhtStructProperty { ScriptStruct: { SourceName: "FPrimaryAssetType", Package.SourceName: "/Script/CoreUObject" } } => "FPrimaryAssetType",
            UhtStructProperty { ScriptStruct: { SourceName: "FPrimaryAssetId", Package.SourceName: "/Script/CoreUObject" } } => "FPrimaryAssetId",
            UhtObjectProperty { CppForm: UhtObjectCppForm.NativeObject or UhtObjectCppForm.TObjectPtrObject,
                Class: { SourceName: "AActor", Package.SourceName: "/Script/Engine" } } => "AActor*",
            UhtObjectProperty { CppForm: UhtObjectCppForm.NativeObject or UhtObjectCppForm.TObjectPtrObject,
                Class: { SourceName: "UObject", Package.SourceName: "/Script/CoreUObject" } } => "UObject*",
            _ => null
        };
        if (name != null && !(nested && name.StartsWith('T'))) return Interop.FrameCodec.FromNative(name)?.Native;
        if (field is UhtStructProperty record) return references.Value(record.ScriptStruct);
        if (field is UhtArrayProperty array && NativeType(array.ValueProperty, references, true) is { } item)
            return $"array<{item}>";
        static bool Key(string kind) => kind is "int32" or "FName" or "FString" or "int64" or "uint8" ||
            kind.StartsWith("enum:", StringComparison.Ordinal);
        if (field is UhtSetProperty set && NativeType(set.ValueProperty, references, true) is { } element && Key(element))
            return $"set<{element}>";
        if (field is UhtMapProperty map && NativeType(map.KeyProperty, references, true) is { } key && Key(key) &&
            NativeType(map.ValueProperty, references, true) is { } value) return $"map<{key},{value}>";
        return null;
    }

    private static (UhtClass[] Additional, ComponentProperty[]? Properties) ReadComponentApi(UhtSession session, UhtClass root)
    {
        var api = ReadApi();
        api.Remove("$auto", out var automatic);
        api.Remove("$properties", out var fields);
        var properties = new List<ComponentProperty>();
        var requested = new HashSet<string>(StringComparer.Ordinal);
        var owners = new Dictionary<string, UhtClass>(StringComparer.Ordinal);
        foreach (string key in fields ?? [])
        {
            if (string.IsNullOrEmpty(key) || !Regex.IsMatch(key, @"\AU[A-Za-z0-9_]+\.[A-Za-z][A-Za-z0-9_]*\z", RegexOptions.CultureInvariant))
                throw new UhtException($"Expected UComponentClass.FieldName in $properties, found '{key}'.");
            if (!requested.Add(key))
                throw new UhtException($"Duplicate property '{key}' in $properties.");
            int dot = key.IndexOf('.');
            string name = key[..dot];
            if (!owners.TryGetValue(name, out var owner))
            {
                owner = FindClass(session, "Engine", name);
                if (!owner.IsChildOf(root))
                    throw new UhtException($"Expected an Engine component for $properties entry '{key}'.");
                owners.Add(name, owner);
            }
            string fieldName = key[(dot + 1)..];
            var field = owner.Children.OfType<UhtProperty>().SingleOrDefault(p => p.SourceName == fieldName)
                ?? throw new UhtException($"No directly declared UPROPERTY '{key}'. Use the component that declares the field.");
            properties.Add(ReadComponentProperty(owner, field, required: true)!);
        }
        // An owner with an empty method list still requests its proxy. Only scan selected
        // owners; their intermediate bases are needed for the proxy hierarchy, not for calls.
        var additional = api.Keys.Concat(automatic ?? []).Concat(owners.Keys).Except(WorldClasses, StringComparer.Ordinal)
            .Except(WidgetClasses.Append("UWidget"), StringComparer.Ordinal)
            .Order(StringComparer.Ordinal).Select(name => owners.GetValueOrDefault(name) ?? FindClass(session, "Engine", name)).ToArray();
        return (additional, properties.Count == 0 ? null : properties.OrderBy(p => p.Owner, StringComparer.Ordinal)
            .ThenBy(p => p.Name, StringComparer.Ordinal).ToArray());
    }

    private static ComponentProperty? ReadComponentProperty(UhtClass owner, UhtProperty field, bool required)
    {
        string name = field.SourceName;
        string key = $"{owner.SourceName}.{name}";
        ComponentProperty? Reject(string message) => required ? throw new UhtException(message) : null;
        const EPropertyFlags visible = EPropertyFlags.BlueprintVisible | EPropertyFlags.NativeAccessSpecifierPublic;
        const EPropertyFlags excluded = EPropertyFlags.EditorOnly | EPropertyFlags.Deprecated | EPropertyFlags.Net | EPropertyFlags.RepNotify;
        if (field.DefineScope != UhtDefineScope.None || field.ArrayDimensions != null || field.PropertyCategory != UhtPropertyCategory.Member ||
            !field.PropertyFlags.HasFlag(visible) || (field.PropertyFlags & excluded) != 0 ||
            field.MetaData.ContainsKey("DeprecatedProperty") || field.MetaData.ContainsKey("DeprecationMessage") ||
            HasDeprecatedDeclaration(field) ||
            field.MetaData.ContainsKey("BlueprintProtected") || field.MetaData.ContainsKey("BlueprintInternalUseOnly"))
            return Reject($"'{key}' must be a public, runtime, Blueprint-visible, non-replicated scalar property.");
        // Accept plain public fields only. A direct access must never bypass native accessors,
        // Blueprint accessors or field notification hooks.
        if (field.PropertyExportFlags != UhtPropertyExportFlags.Public || field.Getter != null || field.Setter != null ||
            field.MetaData.ContainsKey("BlueprintGetter") || field.MetaData.ContainsKey("BlueprintSetter"))
            return Reject($"'{key}' has accessors or special export flags. Bind its functions instead.");
        string? type = field switch
        {
            UhtBoolProperty => "bool",
            UhtIntProperty => "int32",
            UhtFloatProperty => "float",
            UhtDoubleProperty => "double",
            _ => null
        };
        if (type == null)
            return Reject($"Unsupported type for '{key}'. Expected bool, int32, float or double.");
        if (!TryBound("ClampMin", out double? min) || !TryBound("ClampMax", out double? max) || min > max)
            return Reject($"Invalid clamp range for '{key}'.");
        return new ComponentProperty(owner.SourceName, name, type, !field.PropertyFlags.HasFlag(EPropertyFlags.BlueprintReadOnly), min, max);

        bool TryBound(string metadata, out double? bound)
        {
            bound = null;
            if (!field.MetaData.TryGetValue(metadata, out string? value))
                return true;
            string text = value.Trim();
            if (text.EndsWith('f') || text.EndsWith('F')) text = text[..^1];
            if (!double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out double number) ||
                !double.IsFinite(number) || type == "bool" || type == "float" && !float.IsFinite((float)number) ||
                type == "int32" && (number is < int.MinValue or > int.MaxValue || number != Math.Truncate(number)))
                return false;
            bound = number;
            return true;
        }
    }

    private static string? ComponentHeader(UhtClass type)
    {
        var file = type.HeaderFile;
        string path = file.IncludeFilePath.Replace('\\', '/');
        if (file.HeaderFileType is not (UhtHeaderFileType.Classes or UhtHeaderFileType.Public) ||
            (type.ClassFlags & (EClassFlags.RequiredAPI | EClassFlags.MinimalAPI)) == 0 ||
            type.ClassFlags.HasFlag(EClassFlags.Deprecated) ||
            !Regex.IsMatch(path, @"\A(?:[A-Za-z0-9_]+/)*[A-Za-z0-9_]+\.h\z", RegexOptions.CultureInvariant))
        {
            return null;
        }
        return path;
    }

    private static IEnumerable<Component> ReadComponents(UhtSession session, UhtClass root, UhtClass[] additional)
    {
        var script = FindClass(session, "OrbitBridge", "UOrbitScriptComponent");
        // Legacy [OrbitScript] wrappers need a generated proxy. [UClass] component
        // types already exist in the game DLL and must never be cached by the SDK.
        var generated = script.HeaderFile.Module.Headers
            .Where(h => h.FileNameWithoutExtension == "OrbitScriptTypes")
            .SelectMany(h => h.Children).OfType<UhtClass>()
            .Where(c => c.IsChildOf(script) && !c.MetaData.ContainsKey("OrbitManagedComponent"));
        var depths = new Dictionary<UhtClass, int>();
        foreach (var type in ComponentLeaves.Select(name => FindClass(session, "Engine", name)).Append(script).Concat(generated))
        {
            Include(type);
        }
        var builtIn = depths.Keys.Except(additional).ToHashSet();
        foreach (var type in additional)
        {
            if (!type.IsChildOf(root))
            {
                throw new UhtException($"Expected a runtime UActorComponent subclass, found Engine.{type.SourceName}.");
            }
            Include(type);
        }
        return depths.OrderBy(p => p.Value).ThenBy(p => p.Key.SourceName, StringComparer.Ordinal)
            .Select(p => Describe(p.Key));

        Component Describe(UhtClass type)
        {
            string parent = type.SuperClass!.SourceName;
            if (builtIn.Contains(type)) return new(type.SourceName, parent);
            var module = type.HeaderFile.Module;
            if (module.ShortName == "Engine")
                return new(type.SourceName, parent, ComponentHeader(type) ??
                    throw new UhtException($"Expected an exported Engine component in a public header, found {type.SourceName}."));
            // Do not generate #includes or a reverse dependency from OrbitBridge to the game.
            bool spawnable = !type.ClassFlags.HasFlag(EClassFlags.Abstract) &&
                type.ClassWithin == session.UObject && type.MetaData.ContainsKey("BlueprintSpawnableComponent");
            return new(type.SourceName, parent, Module: module.ShortName, RuntimeSpawnable: spawnable);
        }

        int Include(UhtClass type)
        {
            if (depths.TryGetValue(type, out int depth))
            {
                return depth;
            }
            if (type.SuperClass == null || type.DefineScope != UhtDefineScope.None)
            {
                throw new UhtException($"Expected a runtime UActorComponent subclass, found {type.SourceName}.");
            }
            depth = type == root ? 0 : Include(type.SuperClass) + 1;
            depths.Add(type, depth);
            return depth;
        }
    }

    private static IEnumerable<EnumDefinition> ReadEnums(IEnumerable<UhtEnum> enums, bool allowFlags = false)
    {
        foreach (var type in enums.OrderBy(e => e.FullyQualifiedCppType, StringComparer.Ordinal))
        {
            // UHT uses -1 for expressions it cannot resolve. Flags need a separate mask contract.
            // Bitflags metadata alone may store bit indices, not masks. Only UENUM(Flags)
            // gives us a bitfield contract that survives cooking.
            bool flags = type.EnumFlags.HasFlag(EEnumFlags.Flags);
            if ((flags ? !allowFlags : type.MetaData.ContainsKey("Bitflags")) ||
                type.EnumValues.Any(v => v.Value is < 0 or > int.MaxValue))
            {
                continue;
            }

            var values = new List<EnumValue>();
            var seen = new HashSet<int>();
            for (int i = 0; i < type.EnumValues.Count; i++)
            {
                var entry = type.EnumValues[i];
                string name = type.GetShortEnumName(entry.Name);
                if (type.MetaData.ContainsKey("Hidden", i) || type.MetaData.ContainsKey("Deprecated", i) ||
                    name.Equals("MAX", StringComparison.OrdinalIgnoreCase) || name.EndsWith("_MAX", StringComparison.OrdinalIgnoreCase) ||
                    name.EndsWith("_DEPRECATED", StringComparison.OrdinalIgnoreCase) || !seen.Add((int)entry.Value))
                {
                    continue;
                }
                values.Add(new EnumValue(name, (int)entry.Value));
            }
            if (values.Count != 0)
            {
                yield return new EnumDefinition(type.FullyQualifiedCppType, values.ToArray());
            }
        }
    }

    private static IEnumerable<Method> ReadFunctions(UhtClass owner, HashSet<UhtEnum>? enums = null,
        bool includeInlineParameters = false, bool reflected = false, bool library = false, ReferenceCatalog? references = null)
    {
        const EFunctionFlags required = EFunctionFlags.Public | EFunctionFlags.Native;
        const EFunctionFlags excluded = EFunctionFlags.EditorOnly | EFunctionFlags.Delegate;
        var inline = enums != null && !reflected ? InlineDefinitions(owner) : null;
        Func<UhtProperty, string> typeName = enums != null ? FunctionType : TypeName;
        foreach (UhtFunction method in owner.Children.OfType<UhtFunction>())
        {
            if (method.DefineScope != UhtDefineScope.None || !method.FunctionFlags.HasFlag(required) ||
                method.FunctionFlags.HasFlag(EFunctionFlags.Static) != library ||
                (method.FunctionFlags & excluded) != 0 || method.Deprecated)
            {
                continue;
            }

            var parameters = method.ParameterProperties.ToArray().Cast<UhtProperty>();
            string[] args = parameters.Select(typeName).ToArray();
            string result = method.ReturnProperty is { } value ? typeName(value) : "void";
            if (enums == null)
            {
                yield return new Method(owner.SourceName, method.SourceName, result, args);
                continue;
            }

            foreach (var property in parameters.Append(method.ReturnProperty))
            {
                UhtEnum? type = property switch
                {
                    UhtEnumProperty e => e.Enum,
                    UhtByteProperty b => b.Enum,
                    _ => null
                };
                if (!reflected && type != null)
                {
                    enums.Add(type);
                }
            }
            var flags = method.FunctionFlags;
            bool exposed = reflected || owner.ClassFlags.HasFlag(EClassFlags.RequiredAPI) || flags.HasFlag(EFunctionFlags.RequiredAPI) ||
                inline!.Contains(method) || (args.Length == 0 || includeInlineParameters) && HasInlineDefinition(owner, method, parameters);
            yield return new Method(owner.SourceName, method.SourceName, result, args,
                parameters.Select(p => p.SourceName).ToArray(), flags.HasFlag(EFunctionFlags.BlueprintCallable),
                IsMarked(method, "BlueprintInternalUseOnly") || IsMarked(method, "BlueprintProtected") ||
                    reflected && (IsMarked(method, "Latent") || method.FunctionExportFlags.HasFlag(UhtFunctionExportFlags.CustomThunk) ||
                        method.MetaData.ContainsKey("WorldContext") || method.SourceName != method.EngineName) ||
                    method.MetaData.GetValueOrDefault("Category").Equals("Editor", StringComparison.OrdinalIgnoreCase),
                IsMarked(method, "DeprecatedFunction") || HasDeprecatedDeclaration(method) ||
                    method.MetaData.GetValueOrDefault("DisplayName").Contains("(Deprecated)", StringComparison.OrdinalIgnoreCase),
                flags.HasFlag(EFunctionFlags.Net), exposed, library ? owner.HeaderFile.Module.ShortName : null,
                references != null && method.SourceName == method.EngineName ? NativeFunction(method, references) : null);
        }
    }

    // Native deprecation attributes immediately before UPROPERTY/UFUNCTION do not set reflection flags.
    private static bool HasDeprecatedDeclaration(UhtType type)
    {
        ReadOnlySpan<char> header = type.HeaderFile.Data.Span;
        if (!header.Contains("UE_DEPRECATED(", StringComparison.Ordinal)) return false;
        int line = 0;
        bool deprecated = false;
        foreach (var text in header.EnumerateLines())
        {
            if (++line < type.LineNumber - 2) continue;
            if (line > type.LineNumber) break;
            var declaration = text.TrimStart();
            if (declaration.StartsWith("UE_DEPRECATED(")) deprecated = true;
            else if (deprecated && (declaration.StartsWith("UPROPERTY(") || declaration.StartsWith("UFUNCTION(")))
                return true;
        }
        return false;
    }

    private static bool IsMarked(UhtFunction method, string key)
    {
        return method.MetaData.TryGetValue(key, out string? value) &&
            (string.IsNullOrEmpty(value) || method.MetaData.GetBoolean(key));
    }

    private static HashSet<UhtFunction> InlineDefinitions(UhtClass owner)
    {
        var functions = new HashSet<UhtFunction>();
        foreach (var declaration in owner.Declarations ?? [])
        {
            // UE 5.7 records the declaration including a terminal ';' but skips the body of in-class definitions.
            if (declaration.Function is { } method && declaration.Tokens.Length > 0 &&
                owner.HeaderFile.Data.Span[declaration.Tokens[^1].InputEndPos..].TrimStart().StartsWith("{"))
            {
                functions.Add(method);
            }
        }
        return functions;
    }

    // UHT does not mark out-of-class inline definitions as RequiredAPI. Match only the exact signature.
    private static bool HasInlineDefinition(UhtClass owner, UhtFunction method, IEnumerable<UhtProperty> arguments)
    {
        // Legacy enum returns use TEnumAsByte in the thunk and the enum name in the C++ signature.
        string nativeResult = method.ReturnProperty?.AppendText(new StringBuilder(), UhtPropertyTextType.ClassFunctionArgOrRetVal).ToString() ?? "void";
        string signature = Regex.Escape($"{nativeResult} {owner.SourceName}::{method.SourceName}");
        string parameters = string.Join(@",\s*", arguments.Select(p =>
        {
            var text = new StringBuilder();
            p.AppendFullDecl(text, UhtPropertyTextType.ClassFunctionArgOrRetVal, skipParameterName: true);
            return Regex.Escape(text.ToString().TrimEnd()) + @"\s+" + Regex.Escape(p.SourceName);
        }));
        string pattern = $@"(?m)^[\t ]*(?:inline|FORCEINLINE)[\t ]+{signature}\({parameters}\)\s*(?:const\s*)?\{{";
        return Regex.IsMatch(owner.HeaderFile.Data.Span, pattern, RegexOptions.CultureInvariant, TimeSpan.FromSeconds(1));
    }

    private static string FunctionType(UhtProperty property)
    {
        var text = new StringBuilder();
        var flags = property.PropertyFlags;
        // UHT marks returns as OutParm as well, even for values returned by copy.
        if (flags.HasFlag(EPropertyFlags.ReturnParm))
        {
            return property.AppendText(text, UhtPropertyTextType.FunctionThunkRetVal).ToString();
        }
        if (flags.HasFlag(EPropertyFlags.OutParm) && !flags.HasFlag(EPropertyFlags.ConstParm))
        {
            text.Append(flags.HasFlag(EPropertyFlags.ReferenceParm) ? "ref " : "out ");
        }
        property.AppendFullDecl(text, UhtPropertyTextType.ClassFunctionArgOrRetVal, skipParameterName: true);
        return text.ToString().TrimEnd();
    }

    private static IEnumerable<Method> ReadMethods(UhtClass widget)
    {
        var emitted = new HashSet<string>(StringComparer.Ordinal);
        foreach (Method method in ReadFunctions(widget))
        {
            emitted.Add(method.Name);
            yield return method;
        }

        // UHT resolves native accessors such as UProgressBar::GetPercent even without UFUNCTION.
        foreach (UhtProperty field in widget.Children.OfType<UhtProperty>())
        {
            if (field.DefineScope != UhtDefineScope.None || !field.HasGetterOrSetter)
            {
                continue;
            }

            if (field.Getter is { } getter && field.PropertyExportFlags.HasFlag(UhtPropertyExportFlags.GetterFound)
                && emitted.Add(getter))
            {
                yield return new Method(widget.SourceName, getter, TypeName(field), []);
            }
            if (field.Setter is { } setter && field.PropertyExportFlags.HasFlag(UhtPropertyExportFlags.SetterFound)
                && emitted.Add(setter))
            {
                yield return new Method(widget.SourceName, setter, "void", [TypeName(field)]);
            }
        }
    }

    private static string TypeName(UhtProperty property)
    {
        return property is UhtBoolProperty ? "bool" : property.GetUserFacingDecl();
    }

    private static IEnumerable<Widget> ReadWidgets(UhtClass panel)
    {
        foreach (UhtProperty field in panel.Children.OfType<UhtProperty>())
        {
            if (!field.MetaData.ContainsKey("OrbitBind"))
            {
                continue;
            }

            if (field is not UhtObjectProperty { CppForm: UhtObjectCppForm.TObjectPtrObject } reference ||
                !WidgetClasses.Contains(reference.Class.SourceName) || field.DefineScope != UhtDefineScope.None ||
                field.ArrayDimensions != null)
            {
                throw new InvalidOperationException($"{panel.SourceName}.{field.SourceName} must be a single " +
                    $"runtime TObjectPtr<T> with T in [{string.Join(", ", WidgetClasses)}].");
            }

            yield return new Widget(field.SourceName, reference.Class.SourceName);
        }
    }
}
