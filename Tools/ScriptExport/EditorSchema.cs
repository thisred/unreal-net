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
            surface.Functions.All(m => !ScriptSurface.UsesFrame(m) && ScriptSurface.KindOf(m) != FunctionKind.Delegate))
        {
            _actors.Add(type, surface);
        }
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
            functions = pair.Value.Functions.Count == 0 ? null : pair.Value.Functions.Select(method => new
            {
                name = method.Name,
                kind = ScriptSurface.KindOf(method).ToString(),
                argument = method.GetParameters() is [var parameter] ? ScriptSurface.ParameterName(parameter) : "",
                returnsInt = method.ReturnType == typeof(int)
            })
        });
        return JsonSerializer.Serialize(new { staticHash, actors }, Options);
    }
}
