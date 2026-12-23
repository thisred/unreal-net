using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal sealed class EditorSchema
{
    private readonly Dictionary<Type, ScriptSurface> _actors = [];

    internal void IncludeActor(Type type, ScriptSurface surface)
    {
        if (surface.IsActor && !surface.OverridesDamage && surface.Functions.Count == 0 &&
            surface.Properties.All(p => p.NativeType is "int32" or "float" or "bool"))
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
            // Field indices are the ABI slots used by ScriptBinder, including read-only properties.
            fields = pair.Value.Properties.Select(property => new
            {
                name = property.Name,
                kind = property.NativeType,
                defaultValue = property.NativeType == "float" ? property.Default.TrimEnd('f', 'F') : property.Default,
                live = property.Live
            })
        });
        return JsonSerializer.Serialize(new { staticHash, actors });
    }
}
