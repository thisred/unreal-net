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
    private readonly Dictionary<Type, ScriptSurface> _actors = [];
    private readonly HashSet<Type> _nativeStructs = [];

    internal void IncludeActor(Type type, ScriptSurface surface)
    {
        // Custom object pins and fields (including nested structs) require a generated native UClass.
        if (surface.ActorBase == ScriptActorBase.Actor && !surface.OverridesDamage && surface.Components.Count == 0 &&
            surface.ObjectReferences.Count == 0 &&
            surface.Properties.All(p => p.Buffered || p.NativeType is "int32" or "float" or "bool"))
        {
            _actors.Add(type, surface);
        }
    }

    internal void RequireNativeReferences(IEnumerable<Type> targets, IEnumerable<ScriptStruct> ordered)
    {
        // A generated pointer requires a native target even when the target has no fields of its own.
        foreach (var target in targets) _actors.Remove(target);

        // A standalone struct may be the only consumer. Children precede parents, so this also
        // retains indirect Actor and component references without moving unrelated editor structs into staticHash.
        foreach (var structure in ordered)
        {
            if (structure.Fields.Any(field => field.ManagedObjectType?.IsAssignableTo(typeof(ActorBehavior)) == true ||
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
        // Native scripts pull in their own enums and structs. Editor-only declarations must not invalidate the native header.
        string header = Program.Generate(scripts.Where(type => _nativeStructs.Contains(type) ||
            !type.IsEnum && !type.IsDefined(typeof(UStructAttribute), false) && !_actors.ContainsKey(type)), report: false);
        string staticHash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(header)));
        var actors = _actors.OrderBy(pair => pair.Key.FullName, StringComparer.Ordinal).Select(pair => new
        {
            managedName = pair.Key.FullName,
            nativeName = pair.Key.Name,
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
        });
        return JsonSerializer.Serialize(new { staticHash, actors }, Options);
    }
}
