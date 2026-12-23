using System.Text.RegularExpressions;

namespace Orbit.Generator;

internal sealed record ComponentDefinition(string Name, string Parent);

internal static class ComponentCatalog
{
    internal static ComponentDefinition[] Order(ComponentDefinition[] components)
    {
        if (components.Length is 0 or > ushort.MaxValue)
        {
            throw new InvalidDataException("Component kinds must fit in the nonzero uint16 range.");
        }

        var classes = new Dictionary<string, ComponentDefinition>(StringComparer.Ordinal);
        foreach (var type in components)
        {
            if (type == null || string.IsNullOrEmpty(type.Name) || type.Name == "UObject" ||
                !Regex.IsMatch(type.Name, @"\AU[A-Za-z0-9_]+\z") || string.IsNullOrEmpty(type.Parent) ||
                !classes.TryAdd(type.Name, type))
            {
                throw new InvalidDataException($"Invalid or duplicate component type '{type?.Name}'.");
            }
        }

        // The three handwritten proxies must match the UHT hierarchy.
        RequireParent("UActorComponent", "UObject");
        RequireParent("USceneComponent", "UActorComponent");
        RequireParent("UPrimitiveComponent", "USceneComponent");

        // The array position plus one is the wire kind. Keep siblings stable even if UHT changes order.
        var children = components.ToLookup(c => c.Parent, StringComparer.Ordinal);
        var ordered = new List<ComponentDefinition>(components.Length);
        ComponentDefinition[] level = [classes["UActorComponent"]];
        while (level.Length > 0)
        {
            ordered.AddRange(level);
            level = level.SelectMany(c => children[c.Name]).OrderBy(c => c.Name, StringComparer.Ordinal).ToArray();
        }
        if (ordered.Count != components.Length)
        {
            var orphan = components.Except(ordered).First();
            throw new InvalidDataException($"Missing parent or cycle in component hierarchy at {orphan.Name} : {orphan.Parent}.");
        }
        return ordered.ToArray();

        void RequireParent(string name, string parent)
        {
            if (!classes.TryGetValue(name, out var type) || type.Parent != parent)
            {
                throw new InvalidDataException($"Expected component hierarchy {name} : {parent}. Run Export-Uht.ps1.");
            }
        }
    }
}
