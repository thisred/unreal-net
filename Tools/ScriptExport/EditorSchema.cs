using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal sealed class EditorSchema
{
    private static readonly JsonSerializerOptions Options = new() { DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull };
    private readonly Dictionary<Type, ScriptSurface> _actors = [];

    internal void IncludeActor(Type type, ScriptSurface surface)
    {
        if (surface.IsActor && !surface.OverridesDamage &&
            surface.Properties.All(p => p.NativeType is "int32" or "float" or "bool") &&
            surface.Functions.All(SupportsFunction))
        {
            _actors.Add(type, surface);
        }
    }

    private static bool SupportsFunction(MethodInfo method)
    {
        return ScriptSurface.KindOf(method) != FunctionKind.Delegate &&
            (method.ReturnType == typeof(void) || SupportsValue(method.ReturnType)) &&
            method.GetParameters().All(parameter => SupportsValue(parameter.ParameterType));
    }

    private static bool SupportsValue(Type type)
    {
        return ScriptSurface.NativeType(type) is "int32" or "float" or "bool" or "FString" or "FVector";
    }

    private static object DescribeFunction(MethodInfo method)
    {
        string name = method.Name;
        string kind = ScriptSurface.KindOf(method).ToString();
        var parameters = method.GetParameters();
        if (!ScriptSurface.UsesFrame(method))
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
        // Hash the same header UHT would see with the editor-managed classes omitted.
        string header = Program.Generate(scripts.Where(type => !_actors.ContainsKey(type)), report: false);
        string staticHash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(header)));
        var actors = _actors.OrderBy(pair => pair.Key.FullName, StringComparer.Ordinal).Select(pair => new
        {
            managedName = pair.Key.FullName,
            nativeName = pair.Key.Name,
            schema = pair.Value.Schema.ToString("X16"),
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
