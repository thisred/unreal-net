using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal sealed class EditorSchema
{
    private static readonly JsonSerializerOptions Options = new() { DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull };
    private readonly Dictionary<Type, ScriptSurface> _classes = [];
    private readonly HashSet<Type> _nativeClasses = [];
    private readonly HashSet<Type> _nativeStructs = [];

    // Shared reflected members of the four Blueprint roots and reserved K2 pins in ReadSignature.
    private static readonly HashSet<string> BlueprintMembers = new(StringComparer.OrdinalIgnoreCase)
    {
        "DispatchManagedFunction", "DispatchManagedFrame", "ManagedClassName", "ManagedDeclaringClass", "ManagedSchema",
        "ManagedPropertySlots", "ManagedPropertyEnums", "ManagedFunctionSlots"
    };
    private static readonly HashSet<string> ReservedPins = new(StringComparer.OrdinalIgnoreCase)
    {
        "None", "ReturnValue", "Self", "Then", "Execute", "OutputDelegate"
    };

    internal void Include(Type type, ScriptSurface surface, bool hasPreview)
    {
        if (!surface.IsUClass) return;
        _classes.Add(type, surface);
        if (hasPreview || (surface.IsActor && surface.ActorBase != ScriptActorBase.Actor) || surface.OverridesDamage ||
            type.IsDefined(typeof(ActorDefaultsAttribute), false) || surface.Components.Count != 0 ||
            surface.ActorClasses.Count != 0 || surface.ObjectReferences.Count != 0 || !CanDescribe(type, surface))
            RequireNative(type);
    }

    private static bool CanDescribe(Type type, ScriptSurface surface)
    {
        // Blueprint asset names and generated struct members need suffix space in FName.
        const int nameSize = 1024;
        if (type.Name.Length >= nameSize - 64 ||
            surface.Enumerations.Values.Any(e => e.Entries.Any(item => e.Type.Name.Length + item.Name.Length >= nameSize - 128)) ||
            surface.Structures.Values.Any(s => s.Type.Name.Length >= nameSize - 128 || s.Fields.Any(f => f.Name.Length >= nameSize - 128)))
            return false;
        return surface.Properties.All(p => !BlueprintMembers.Contains(p.Name) && !PropertyOptions.HasMetadata(p) &&
                (p.Buffered || p.NativeType is "int32" or "float" or "bool")) &&
            !surface.Functions.Any(f => BlueprintMembers.Contains(f.Name) ||
                f.Name.Equals("ExecuteUbergraph", StringComparison.OrdinalIgnoreCase) ||
                f.GetParameters().Any(p => ReservedPins.Contains(ScriptSurface.ParameterName(p))));
    }

    internal void RequireNative(Type type) => _nativeClasses.Add(type);

    private Type Root(Type type)
    {
        while (_classes[type].ManagedBase is { } parent) type = parent;
        return type;
    }

    internal void RequireNativeReferences(IEnumerable<Type> targets, IEnumerable<ScriptStruct> ordered)
    {
        // A generated pointer requires a native target even when the target has no fields of its own.
        foreach (var target in targets) RequireNative(target);

        // A standalone struct may be the only consumer. Children precede parents, so this also
        // retains indirect managed references without moving unrelated editor structs into staticHash.
        foreach (var structure in ordered)
        {
            if (structure.Fields.Any(field => field.ManagedObjectType != null ||
                field.Structure != null && _nativeStructs.Contains(field.Structure.Type)))
                _nativeStructs.Add(structure.Type);
        }
    }

    private static object DescribeFunction(MethodInfo method)
    {
        string name = method.Name;
        string kind = ScriptSurface.KindOf(method).ToString();
        var parameters = method.GetParameters();
        if (ScriptSurface.KindOf(method) != FunctionKind.Delegate && !ScriptSurface.UsesFrame(method))
        {
            return new
            {
                name,
                kind,
                argument = parameters is [var parameter] ? ScriptSurface.ParameterName(parameter) : "",
                returnsInt = method.ReturnType == typeof(int)
            };
        }

        return new
        {
            name,
            kind,
            result = ScriptSurface.NativeType(method.ReturnType),
            parameters = parameters.Select(parameter => new
            {
                name = ScriptSurface.ParameterName(parameter),
                type = ScriptSurface.NativeType(parameter.ParameterType),
                direction = parameter.IsOut ? "out" : parameter.ParameterType.IsByRef ? "ref" : "in"
            })
        };
    }

    internal string Serialize(IEnumerable<Type> scripts)
    {
        // No native class can derive from an editor-only parent. Keep parents, siblings
        // and descendants together regardless of which member required native code.
        var nativeRoots = _nativeClasses.Select(Root).ToHashSet();
        var dynamicClasses = _classes.Where(pair => !nativeRoots.Contains(Root(pair.Key))).ToDictionary();
        // Native scripts pull in their own enums and structs. Editor-only declarations must not invalidate the native header.
        string header = Program.Generate(scripts.Where(type => _nativeStructs.Contains(type) ||
            !type.IsEnum && !type.IsDefined(typeof(UStructAttribute), false) && !dynamicClasses.ContainsKey(type)), report: false);
        string staticHash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(header)));
        var classes = dynamicClasses.OrderBy(pair => pair.Key.FullName, StringComparer.Ordinal).Select(pair => new
        {
            managedName = pair.Key.FullName,
            nativeName = pair.Key.Name,
            kind = pair.Value.IsObject ? "Object" :
                pair.Value.IsComponent ? (pair.Value.IsSceneComponent ? "SceneComponent" : "ActorComponent") : null,
            parent = pair.Value.ManagedBase?.FullName,
            @abstract = pair.Key.IsAbstract ? true : (bool?)null,
            schema = pair.Value.Schema.ToString("X16"),
            enums = pair.Value.Enumerations.Count == 0 ? null :
                pair.Value.Enumerations.Values.OrderBy(e => e.Type.Name, StringComparer.Ordinal).Select(e => new
                {
                    name = e.Type.Name,
                    entries = e.Entries.Select(item => new { name = item.Name, value = item.Value })
                }),
            structs = pair.Value.Structures.Count == 0 ? null :
                ScriptSurface.OrderedStructures(pair.Value.Structures.Values).Select(s => new
                {
                    name = s.Type.Name,
                    fields = s.Fields.Select(field => new { name = field.Name, type = field.Type })
                }),
            // ScriptBinder uses these sequences as ABI slots, including read-only properties and events.
            fields = pair.Value.Properties.Select(property => new
            {
                name = property.Name,
                kind = property.NativeType,
                defaultValue = property.NativeType == "float" ? property.Default.TrimEnd('f', 'F') : property.Default,
                live = property.Live
            }),
            // Omitting empty arrays preserves the original manifest bytes for property-only Actors.
            functions = pair.Value.Functions.Count == 0 ? null : pair.Value.Functions.Select(DescribeFunction)
        }).ToArray();
        var actors = classes.Where(c => c.kind == null);
        var components = classes.Where(c => c.kind is "ActorComponent" or "SceneComponent").ToArray();
        var objects = classes.Where(c => c.kind == "Object").ToArray();
        return JsonSerializer.Serialize(new
        {
            staticHash,
            actors,
            components = components.Length == 0 ? null : components,
            objects = objects.Length == 0 ? null : objects
        }, Options);
    }
}
