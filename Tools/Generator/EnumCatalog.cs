using System.Text.RegularExpressions;

namespace Orbit.Generator;

internal sealed record EnumValue(string Name, int Value);

internal sealed record EnumDefinition(string Type, EnumValue[] Values)
{
    internal string ManagedName
    {
        get { return Type.EndsWith("::Type", StringComparison.Ordinal) ? Type[..^6] : Type; }
    }
}

internal sealed class EnumCatalog
{
    private readonly Dictionary<string, EnumDefinition> _definitions = new(StringComparer.Ordinal);

    internal EnumCatalog(EnumDefinition[] definitions)
    {
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (var definition in definitions)
        {
            if (definition == null || string.IsNullOrEmpty(definition.Type) ||
                !Regex.IsMatch(definition.Type, @"\AE[A-Za-z0-9_]+(?:::Type)?\z") ||
                !names.Add(definition.ManagedName) || definition.Values is not { Length: > 0 })
            {
                throw new InvalidDataException($"Invalid or duplicate UE enum '{definition?.Type}'.");
            }

            var members = new HashSet<string>(StringComparer.Ordinal);
            var numbers = new HashSet<int>();
            foreach (var item in definition.Values)
            {
                if (item == null || string.IsNullOrEmpty(item.Name) || !Regex.IsMatch(item.Name, @"\A[A-Za-z_][A-Za-z0-9_]*\z") ||
                    item.Name == definition.ManagedName || item.Name == "value__" || item.Value < 0 ||
                    item.Name.Equals("MAX", StringComparison.OrdinalIgnoreCase) || item.Name.EndsWith("_MAX", StringComparison.OrdinalIgnoreCase) ||
                    item.Name.EndsWith("_DEPRECATED", StringComparison.OrdinalIgnoreCase) ||
                    !members.Add(item.Name) || !numbers.Add(item.Value))
                {
                    throw new InvalidDataException($"Invalid or duplicate UE enum member '{definition.Type}.{item?.Name}'.");
                }
            }

            _definitions.Add(definition.Type, definition with { Values = definition.Values.OrderBy(v => v.Value).ToArray() });
        }
    }

    internal EnumDefinition[] UsedBy(WorldBinding[] bindings)
    {
        var types = bindings.SelectMany(b => b.Method.Args.Append(b.Method.Result)).Select(NativeType).ToHashSet(StringComparer.Ordinal);
        // ActorWorld collision queries are available even in projects with no primitive methods selected.
        types.Add("ECollisionChannel");
        return _definitions.Values.Where(e => types.Contains(e.Type)).OrderBy(e => e.Type, StringComparer.Ordinal).ToArray();
    }

    internal string? ManagedType(string type)
    {
        return _definitions.GetValueOrDefault(NativeType(type))?.ManagedName;
    }

    internal string Validation(string type, string name)
    {
        string allowed = string.Join(" or ", _definitions[NativeType(type)].Values.Select(v => v.Value));
        return $"if ((int){name} is not ({allowed})) throw new ArgumentOutOfRangeException(nameof({name}));";
    }

    internal string NativeValidation(string type, string arg)
    {
        string invalid = string.Join(" && ", _definitions[NativeType(type)].Values.Select(v => $"{arg} != {v.Value}"));
        return $"if ({invalid}) return -2;";
    }

    private static string NativeType(string type)
    {
        // UHT may spell a legacy enum return as TEnumAsByte<T> even when the C++ method returns T.
        const string wrapper = "TEnumAsByte<";
        if (type.StartsWith("const ", StringComparison.Ordinal))
        {
            type = type[6..];
        }
        return type.StartsWith(wrapper, StringComparison.Ordinal) && type.EndsWith('>') ? type[wrapper.Length..^1] : type;
    }
}
