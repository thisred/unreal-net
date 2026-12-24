using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace Orbit.Generator;

internal sealed record ComponentDefinition(string Name, string Parent)
{
    // Existing proxies have their includes in OrbitBridge.cpp. Keep old surface hashes stable.
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Header { get; init; }

    // Components from other modules are resolved by UE path, never linked into the bridge.
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Module { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public bool? RuntimeSpawnable { get; init; }

    // Native default subobjects require a compile-time header. External components
    // marked BlueprintSpawnableComponent can instead be created by AddComponent<T>.
    [JsonIgnore]
    public string? CreationHeader => Name switch
    {
        "USceneComponent" => "Components/SceneComponent.h",
        "UStaticMeshComponent" => "Components/StaticMeshComponent.h",
        "UBoxComponent" => "Components/BoxComponent.h",
        "UCameraComponent" => "Camera/CameraComponent.h",
        "UChildActorComponent" => "Components/ChildActorComponent.h",
        "UPhysicsHandleComponent" => "PhysicsEngine/PhysicsHandleComponent.h",
        "UCapsuleComponent" or "USphereComponent" or "UPointLightComponent" or "USpringArmComponent" or
        "UInstancedStaticMeshComponent" or "UHierarchicalInstancedStaticMeshComponent" or "UTextRenderComponent" => Header,
        _ => null
    };
}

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
            if (type.Header is { } header &&
                !Regex.IsMatch(header, @"\A(?:[A-Za-z0-9_]+/)*[A-Za-z0-9_]+\.h\z"))
            {
                throw new InvalidDataException($"Invalid component header for {type.Name}: {header}.");
            }
            if ((type.Module != null) != type.RuntimeSpawnable.HasValue ||
                type.Module is { } module && (type.Header != null || module is "Engine" or "OrbitBridge" ||
                    !Regex.IsMatch(module, @"\A[A-Za-z][A-Za-z0-9_]*\z")))
                throw new InvalidDataException($"Invalid reflected component metadata for {type.Name}.");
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
