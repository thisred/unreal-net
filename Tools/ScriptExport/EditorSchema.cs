using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal sealed class EditorSchema
{
    private static readonly JsonSerializerOptions Options = new() { DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull };
    private readonly Dictionary<Type, ScriptSurface> _classes = [];
    private readonly HashSet<Type> _nativeClasses = [];
    private readonly Dictionary<Type, ScriptSurface> _contracts = [];
    private readonly HashSet<Type> _pinned = [];

    private static string? ActorHost(ScriptSurface surface) =>
        surface.NativeActorRoot == typeof(ACameraActor) ? "CameraActor" :
        surface.NativeActorRoot == typeof(AStaticMeshActor) ? "StaticMeshActor" :
        surface.ActorBase == ScriptActorBase.Actor ? null : surface.ActorBase?.ToString();

    // Shared reflected members of Blueprint roots and reserved K2 pins in ReadSignature.
    private static readonly HashSet<string> BlueprintMembers = new(StringComparer.OrdinalIgnoreCase)
    {
        "DispatchManagedFunction", "DispatchManagedFrame", "ManagedClassName", "ManagedDeclaringClass", "ManagedSchema",
        "ManagedPropertySlots", "ManagedPropertyEnums", "ManagedFunctionSlots"
    };
    private static readonly HashSet<string> ReservedPins = new(StringComparer.OrdinalIgnoreCase)
    {
        "None", "ReturnValue", "Self", "Then", "Execute", "OutputDelegate"
    };

    internal void Include(Type type, ScriptSurface surface)
    {
        if (!surface.IsUClass)
        {
            if (surface.IsInterface) _contracts.Add(type, surface);
            _pinned.UnionWith(surface.InterfaceReferences);
            _nativeClasses.UnionWith(surface.ObjectReferences);
            return;
        }
        _classes.Add(type, surface);
        if (surface.NativeObjectHeader != null || (surface.NativeActorHeader != null && ActorHost(surface) == null) ||
            surface.Functions.Any(m => ScriptSurface.Hook(m) != null) ||
            surface.RequiresNativeNetworking ||
            surface.Structures.Values.Any(row => row.IsTableRow) || !CanDescribe(type, surface))
            _nativeClasses.Add(type);
    }

    private static bool CanDescribe(Type type, ScriptSurface surface)
    {
        // Only native constructors can omit the root before the existing Blueprint runs its SCS.
        if (surface.ActorDefaults?.BlueprintRoot == true) return false;
        // The Blueprint compiler reads component requirements from the native parent class.
        if (surface.BoundComponents.Count != 0) return false;
        // Owner constraints and checked call wrappers are native methods, including during PIE.
        if (surface.RequiredOwner != null || surface.Functions.Any(ScriptSurface.ExposesCallStatus)) return false;
        // The dynamic K2 layout uses single-precision pins. Preserve double precision via UHT.
        if (surface.Properties.Any(p => p.NativeType == "double") ||
            surface.Functions.Any(f => f.ReturnType == typeof(double) || f.GetParameters().Any(p =>
                p.ParameterType == typeof(double) || p.ParameterType.GetElementType() == typeof(double)))) return false;
        bool Reserved(string name) => BlueprintMembers.Contains(name) || surface.IsActor &&
            (name.Equals("bOrbitManagedDamage", StringComparison.OrdinalIgnoreCase) ||
             name.Equals("ManagedDefaultComponentCount", StringComparison.OrdinalIgnoreCase) ||
             surface.ActorBase != ScriptActorBase.Actor && name.Equals("ManagedPlayerLayout", StringComparison.OrdinalIgnoreCase) ||
             name.Equals("DefaultSceneRoot", StringComparison.OrdinalIgnoreCase));

        // Blueprint asset names and generated struct members need suffix space in FName.
        const int nameSize = 1024;
        // An SCS root requires a variable name. Preserve other valid FNames
        // (including names with hyphens) through the native constructor path.
        if (surface.ActorDefaults?.RootName is { } root &&
            (surface.RootNameConflict || Reserved(root) || root.Length >= nameSize - 64 ||
             root.Equals("Tags", StringComparison.OrdinalIgnoreCase) ||
             root.Equals("ExecuteUbergraph", StringComparison.OrdinalIgnoreCase) ||
             char.IsAsciiDigit(root[0]) || root.Any(c => !char.IsAsciiLetterOrDigit(c) && c != '_')))
            return false;
        if (type.Name.Length >= nameSize - 64 ||
            surface.ObjectReferences.Any(target => target.Name.Length >= nameSize - 64) ||
            surface.Components.Any(c => c.Name.Length >= nameSize - 64 || Reserved(c.Name)) ||
            surface.ActorClasses.Any(c => Reserved(c.Property.Name)) ||
            // UE 5.9 UUserDefinedEnum::SetEnums requires fewer than 255 entries.
            // A sparse enum may still use 254 as its largest explicit byte value.
            surface.Enumerations.Values.Any(e => e.Entries.Length >= byte.MaxValue ||
                e.Entries.Any(item => e.Type.Name.Length + item.Name.Length >= nameSize - 128)) ||
            surface.Structures.Values.Any(s => s.Type.Name.Length >= nameSize - 128 || s.Fields.Any(f => f.Name.Length >= nameSize - 128)))
            return false;
        return surface.Properties.All(p => !Reserved(p.Name) &&
                (p.Buffered || p.NativeType is "int32" or "float" or "bool")) &&
            !surface.Functions.Any(f => Reserved(f.Name) ||
                f.Name.Equals("ExecuteUbergraph", StringComparison.OrdinalIgnoreCase) ||
                f.GetParameters().Any(p => ReservedPins.Contains(ScriptSurface.ParameterName(p))));
    }

    // Plain Blueprint interfaces can be built from the same function descriptions
    // as their implementations. A typed interface pin still needs a stable native UClass.
    private HashSet<Type> DynamicContracts()
    {
        static bool IsPin(Type type)
        {
            if (type.IsByRef) type = type.GetElementType()!;
            return type.IsGenericType && type.GetGenericTypeDefinition() == typeof(TScriptInterface<>);
        }
        static bool Simple(Type type) => type == typeof(int) || type == typeof(float) || type == typeof(bool) ||
            type == typeof(string) || type == typeof(FVector) || type == typeof(FName) || type == typeof(FText);
        var candidates = _contracts.Where(p => p.Value.InterfaceParent == null && p.Value.Functions.All(method =>
            (method.ReturnType == typeof(void) || Simple(method.ReturnType)) && method.GetParameters().All(pin => Simple(pin.ParameterType))))
            .Select(p => p.Key).ToHashSet();
        candidates.ExceptWith(_pinned);
        foreach (var owner in _classes.Values)
        {
            if (owner.Properties.Any(p => p.InterfaceType != null) ||
                owner.Functions.Any(m => IsPin(m.ReturnType) || m.GetParameters().Any(p => IsPin(p.ParameterType))))
                candidates.ExceptWith(owner.InterfaceReferences);
            foreach (var contract in owner.DeclaredInterfaces)
            {
                if (!candidates.Contains(contract)) continue;
                foreach (var method in _contracts[contract].Functions)
                {
                    var implementation = owner.Functions.Single(m => m.Name == method.Name);
                    if (!method.GetParameters().Select(ScriptSurface.ParameterName)
                        .SequenceEqual(implementation.GetParameters().Select(ScriptSurface.ParameterName)))
                        candidates.Remove(contract);
                }
            }
        }
        return candidates;
    }

    private HashSet<Type> NativeClosure(HashSet<Type> contracts)
    {
        // Inheritance is bidirectional. Other dependencies only flow from
        // a UHT owner to its targets: a Blueprint can use a native class.
        var children = _classes.Where(entry => entry.Value.ManagedBase != null)
            .ToLookup(entry => entry.Value.ManagedBase!, entry => entry.Key);
        var native = new HashSet<Type>(_nativeClasses);
        var pending = new Queue<Type>(native);
        void Require(Type target)
        {
            if (native.Add(target)) pending.Enqueue(target);
        }
        var implementations = _classes.SelectMany(p => p.Value.InterfaceReferences.Select(i => (Contract: i, Owner: p.Key)))
            .ToLookup(p => p.Contract, p => p.Owner);
        foreach (var group in implementations.Where(group => !contracts.Contains(group.Key)))
            foreach (var type in group) Require(type);
        while (pending.TryDequeue(out var next))
        {
            var owner = _classes[next];
            foreach (var contract in owner.InterfaceReferences)
                if (contracts.Remove(contract))
                    foreach (var implementation in implementations[contract]) Require(implementation);
            if (owner.ManagedBase is { } parent) Require(parent);
            foreach (var child in children[next]) Require(child);
            // Includes default subobjects, function pins and nested struct members.
            foreach (var target in owner.ObjectReferences) Require(target);
        }
        return native;
    }

    private static object DescribeFunction(MethodInfo method, Func<string, string> editorType)
    {
        string name = method.Name;
        var role = ScriptSurface.KindOf(method);
        string kind = role.ToString();
        bool? reliable = ScriptSurface.IsRpc(role) && ScriptSurface.IsReliable(method) ? true : null;
        var parameters = method.GetParameters();
        if (role != FunctionKind.Delegate && !ScriptSurface.UsesFrame(method))
        {
            return new
            {
                name,
                kind,
                reliable,
                argument = parameters is [var parameter] ? ScriptSurface.ParameterName(parameter) : "",
                returnsInt = method.ReturnType == typeof(int)
            };
        }

        return new
        {
            name,
            kind,
            reliable,
            result = editorType(ScriptSurface.NativeType(method.ReturnType)),
            parameters = parameters.Select(parameter => new
            {
                name = ScriptSurface.ParameterName(parameter),
                type = editorType(ScriptSurface.NativeType(parameter.ParameterType)),
                direction = parameter.IsOut ? "out" : parameter.ParameterType.IsByRef ? "ref" : "in"
            })
        };
    }

    private static Dictionary<string, object>? DescribeDefaults(ScriptOverrides? defaults) =>
        defaults?.Values.ToDictionary(entry => JsonNamingPolicy.CamelCase.ConvertName(entry.Key), entry => entry.Value);

    internal string Serialize(IEnumerable<Type> scripts, string blueprintStamp = "")
    {
        var contracts = DynamicContracts();
        var native = NativeClosure(contracts);
        var dynamicClasses = _classes.Where(pair => !native.Contains(pair.Key)).ToDictionary();
        string[]? References(ScriptSurface surface, bool useNative)
        {
            if (surface.ObjectReferences.Count == 0) return null;
            var routes = surface.ObjectReferences.Where(target => native.Contains(target) == useNative)
                .Select(target => target.FullName!).Order(StringComparer.Ordinal).ToArray();
            return routes.Length == 0 ? null : routes;
        }
        // Native owners pull in their full struct graph. An unused struct must not
        // force the classes it can hold into the native registry.
        string header = Program.Generate(scripts.Where(type =>
            !type.IsEnum && type.GetCustomAttribute<UStructAttribute>() is not { DataTableRow: false } &&
            !contracts.Contains(type) && !dynamicClasses.ContainsKey(type)), report: false);
        string staticHash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(header + blueprintStamp)));
        // Blueprint pins, struct members and containers must reference the same persistent
        // asset. Match complete tokens so renaming FItem never rewrites FItemStack.
        var aliases = dynamicClasses.Values.SelectMany(surface => surface.Structures.Values)
            .Where(s => s.FormerName != null).DistinctBy(s => s.Type)
            .ToDictionary(s => s.Type.Name, s => s.EditorName, StringComparer.Ordinal);
        string EditorType(string type) => aliases.Count == 0 ? type :
            Regex.Replace(type, @"[A-Za-z_][A-Za-z0-9_]*", match => aliases.GetValueOrDefault(match.Value, match.Value));

        var classes = dynamicClasses.OrderBy(pair => pair.Key.FullName, StringComparer.Ordinal).Select(pair => new
        {
            managedName = pair.Key.FullName,
            interfaces = pair.Value.DeclaredInterfaces.Count == 0 ? null : pair.Value.DeclaredInterfaces.Select(contract => new
            {
                name = contract.FullName,
                schema = _contracts[contract].Schema.ToString("X16"),
                methods = _contracts[contract].Functions.Select(m => m.Name)
            }),
            nativeName = pair.Key.Name,
            kind = pair.Value.IsObject ? "Object" :
                pair.Value.IsComponent ? (pair.Value.IsSceneComponent ? "SceneComponent" : "ActorComponent") : null,
            managedDamage = pair.Value.HasDamageBridge ? true : (bool?)null,
            actorBase = ActorHost(pair.Value),
            defaultPlayer = pair.Value.DefaultPawn || pair.Value.DefaultPlayerController ? true : (bool?)null,
            actorDefaults = pair.Value.ActorDefaults is { } defaults ? new
            {
                rootName = defaults.RootName ?? "",
                tags = defaults.Tags,
                tickGroup = defaults.TickGroup.ToString()
            } : null,
            characterDefaults = DescribeDefaults(pair.Value.CharacterDefaults),
            editorPreview = pair.Value.EditorPreview is { } preview ? new
            {
                name = preview.Name,
                lightScaleProperty = preview.LightScaleProperty
            } : null,
            parent = pair.Value.ManagedBase?.FullName,
            @abstract = pair.Key.IsAbstract ? true : (bool?)null,
            references = References(pair.Value, useNative: false),
            nativeReferences = References(pair.Value, useNative: true),
            schema = pair.Value.Schema.ToString("X16"),
            enums = pair.Value.Enumerations.Count == 0 ? null :
                pair.Value.Enumerations.Values.OrderBy(e => e.Type.Name, StringComparer.Ordinal).Select(e => new
                {
                    name = e.Type.Name,
                    entries = e.Entries.Select(item => new { name = item.Name, value = item.Value })
                }),
            structs = pair.Value.Structures.Count == 0 ? null :
                ScriptSurface.OrderedStructures(pair.Value.Structures.Values, editor: true).Select(s => new
                {
                    name = s.EditorName,
                    displayName = s.FormerName == null ? null : s.Type.Name,
                    fields = s.Fields.Select(field => new
                    {
                        name = field.Name,
                        type = EditorType(field.Type),
                        formerName = field.FormerName
                    })
                }),
            // ScriptBinder uses these sequences as ABI slots, including read-only properties and events.
            fields = pair.Value.Properties.Select(property => new
            {
                name = property.Name,
                kind = EditorType(property.NativeType),
                defaultValue = property.NativeType == "float" ? property.Default.TrimEnd('f', 'F') : property.Default,
                live = property.Live,
                replicated = property.Replicated ? true : (bool?)null,
                replicatedUsing = property.ReplicatedUsing,
                condition = property.Condition == LifetimeCondition.None ? null : (int?)property.Condition,
                // C# must still be able to write replicated values exposed read-only to Blueprint.
                blueprintReadOnly = property.Replicated && !property.BlueprintReadWrite ? true : (bool?)null,
                formerName = property.NativeFormerName,
                category = property.Metadata?.Category,
                toolTip = property.Metadata?.ToolTip,
                editCondition = property.Metadata?.EditCondition,
                clampMin = property.Metadata?.ClampMin,
                clampMax = property.Metadata?.ClampMax,
                visibleInstanceOnly = property.Metadata?.VisibleInstanceOnly == true ? true : (bool?)null
            }),
            // Component slots follow ALL properties on the concrete class, including inherited ones.
            defaultComponents = pair.Value.Components.Count == 0 ? null : pair.Value.Components.Select(component => new
            {
                name = component.Name,
                type = component.NativeType,
                parent = component.Parent ?? "",
                root = component.IsRoot,
                scene = component.IsScene,
                cameraDefaults = DescribeDefaults(component.CameraDefaults)
            }),
            // TSubclassOf<AActor> is read by name. Its managed constraint is
            // checked on binding and does not link the two class registries.
            actorClasses = pair.Value.ActorClasses.Count == 0 ? null : pair.Value.ActorClasses.Select(selection => new
            {
                name = selection.Property.Name,
                baseType = selection.BaseType
            }),
            // Omitting empty arrays preserves the original manifest bytes for property-only Actors.
            functions = pair.Value.Functions.Count == 0 ? null : pair.Value.Functions.Select(method => DescribeFunction(method, EditorType))
        }).ToArray();
        var actors = classes.Where(c => c.kind == null);
        var components = classes.Where(c => c.kind is "ActorComponent" or "SceneComponent").ToArray();
        var objects = classes.Where(c => c.kind == "Object").ToArray();
        return JsonSerializer.Serialize(new
        {
            staticHash,
            blueprintContract = blueprintStamp.Length == 0 ? null : blueprintStamp,
            actors,
            components = components.Length == 0 ? null : components,
            objects = objects.Length == 0 ? null : objects
        }, Options);
    }
}
