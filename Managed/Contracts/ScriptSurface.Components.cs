using System.Reflection;
using System.Runtime.CompilerServices;
using System.Text;
using Orbit.Bindings;

namespace Orbit.Contracts;

internal sealed record ScriptActorDefaults(string? RootName, string[] Tags, ScriptTickGroup TickGroup)
{
    internal void AppendTo(StringBuilder shape)
    {
        // Root names and tags cannot contain the schema separators ':' or '|'.
        shape.Append("|actor-defaults:").Append(RootName).Append(':').Append(TickGroup);
        foreach (var tag in Tags) shape.Append(':').Append(tag);
    }
}

internal sealed record ScriptComponent(PropertyInfo Property, string? Parent, string? Header, bool IsRoot)
{
    internal string Name => Property.Name;
    internal string NativeType => Property.PropertyType.Name;
    internal bool IsScene => Property.PropertyType.IsAssignableTo(typeof(USceneComponent));
    // A managed class is emitted in the same header as its owner.
    internal bool IsManaged => Header == null;
}

internal sealed partial class ScriptSurface
{
    internal List<ScriptComponent> Components { get; } = [];
    internal List<(PropertyInfo Property, string BaseType)> ActorClasses { get; } = [];
    internal ScriptActorDefaults? ActorDefaults { get; }
    internal bool RootNameConflict { get; }

    private ScriptActorDefaults? ResolveActorDefaults(Type type, ScriptActorDefaults? inherited)
    {
        // Subobject names are case-insensitive, including components declared on descendants.
        if (inherited?.RootName is { } root && Components.Skip(InheritedComponentCount)
                .Any(c => c.Name.Equals(root, StringComparison.OrdinalIgnoreCase)))
            throw new InvalidDataException($"Default component conflicts with inherited RootName '{root}' on {type.FullName}.");
        if (type.GetCustomAttribute<ActorDefaultsAttribute>(false) is not { } defaults) return inherited;
        if (!IsActor)
            throw new InvalidDataException($"[ActorDefaults] requires a [UClass] actor on {type.FullName}.");
        if (defaults.RootName is { } name)
        {
            if (ActorBase != ScriptActorBase.Actor)
                throw new InvalidDataException($"RootName requires a plain AActor on {type.FullName}.");
            if (ManagedBase != null)
                throw new InvalidDataException($"Declare RootName on the first [UClass] in the hierarchy of {type.FullName}.");
            if (Components.Any(c => c.IsRoot))
                throw new InvalidDataException($"RootName conflicts with [DefaultComponent(Root = true)] on {type.FullName}.");
            if (!ValidName(name, tag: false) || name.Equals("OrbitActorBridge", StringComparison.OrdinalIgnoreCase) ||
                Components.Any(c => c.Name.Equals(name, StringComparison.OrdinalIgnoreCase)))
                throw new InvalidDataException($"Invalid or conflicting RootName on {type.FullName}.");
        }
        if (!Enum.IsDefined(defaults.TickGroup))
            throw new InvalidDataException($"Invalid TickGroup on {type.FullName}.");
        if (defaults.Tags == null)
            throw new InvalidDataException($"Tags cannot be null on {type.FullName}.");
        var declared = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var tag in defaults.Tags)
            if (!ValidName(tag, tag: true) || !declared.Add(tag))
                throw new InvalidDataException($"Invalid or duplicate actor tag on {type.FullName}.");

        if (defaults.RootName == null && defaults.Tags.Length == 0 && defaults.TickGroup == ScriptTickGroup.Inherit)
            return inherited;
        // Mirror the C++ constructor chain: AddUnique preserves the first spelling,
        // and an omitted tick group leaves the parent's actor and script ticks alone.
        var tags = inherited == null ? defaults.Tags :
            inherited.Tags.Concat(defaults.Tags).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
        var tick = defaults.TickGroup == ScriptTickGroup.Inherit && inherited != null ? inherited.TickGroup : defaults.TickGroup;
        return new(defaults.RootName ?? inherited?.RootName, tags, tick);

        static bool ValidName(string? name, bool tag) =>
            !string.IsNullOrEmpty(name) && name.Length < 1024 && !name.Equals("None", StringComparison.OrdinalIgnoreCase) &&
            name.All(c => char.IsLetterOrDigit(c) || c is '_' or '-' || (tag && c == '.'));
    }

    private void ReserveComponentMembers(HashSet<string> names)
    {
        names.UnionWith(["OrbitComponentType", "OrbitComponent", "ScriptName", "IsScriptBound", "GetManagedOwner",
            "BeginScript", "TickScript", "EndScript", "DispatchNamedEvent", "CanEditChange",
            "ActorKey", "AttemptedMount", "bTickFailed", "UActorComponent", "USceneComponent",
            "World", "Owner", "Id", "GetScript", "GetOwner", "DestroyComponent", "ComponentTags", "PrimaryComponentTick",
            "CreationMethod", "bAutoActivate", "bIsActive", "OnComponentActivated", "OnComponentDeactivated"]);
        if (IsSceneComponent)
            names.UnionWith(["RelativeLocation", "RelativeRotation", "RelativeScale3D", "AttachParent",
                "AttachChildren", "AttachSocketName", "Mobility", "bVisible", "bHiddenInGame"]);
    }

    private void AddActorClass(PropertyInfo property, ActorClassPropertyAttribute attribute)
    {
        string member = $"{property.DeclaringType!.Name}.{property.Name}";
        if (!IsActor || property.IsDefined(typeof(UPropertyAttribute)) || property.IsDefined(typeof(DefaultComponentAttribute)))
            throw new InvalidDataException($"[ActorClassProperty] requires a [UClass] member without other property markers on {member}.");
        if (ReservedComponentNames.Contains(property.Name) || property.Name.Length > 1023)
            throw new InvalidDataException($"Reserved actor class property name {member}.");
        if (property.PropertyType != typeof(ActorClass) ||
            property.GetMethod is not { IsPublic: true, IsStatic: false } ||
            property.SetMethod is not { IsPrivate: true } || property.GetIndexParameters().Length != 0 ||
            !property.GetMethod.IsDefined(typeof(CompilerGeneratedAttribute)) ||
            !property.SetMethod.IsDefined(typeof(CompilerGeneratedAttribute)) ||
            property.SetMethod.ReturnParameter.GetRequiredCustomModifiers().Contains(typeof(IsExternalInit)) ||
            new NullabilityInfoContext().Create(property).ReadState != NullabilityState.Nullable)
            throw new InvalidDataException($"Expected a public ActorClass? auto-property with a private setter on {member}.");
        if (attribute.BaseType is { } required && (!required.IsAssignableTo(typeof(AActor)) ||
            !required.IsDefined(typeof(UClassAttribute), false) || required.Assembly != property.DeclaringType.Assembly))
            throw new InvalidDataException($"Expected a project [UClass] constraint on {member}.");
        ActorClasses.Add((property, attribute.BaseType?.FullName ?? ""));
    }

    // FName folds case. AOrbitManagedActor has an existing root and a script bridge subobject.
    private static readonly HashSet<string> ReservedComponentNames = new(StringComparer.OrdinalIgnoreCase)
    {
        "None", "OrbitRoot", "OrbitActorBridge", "RootComponent", "Owner", "Instigator", "PrimaryActorTick",
        "InstanceComponents", "BlueprintCreatedComponents", "CreateDefaultSubobject",
        "Slot", "Out", "StaticClass", "GENERATED_BODY"
    };

    private void AddDefaultComponent(PropertyInfo property, DefaultComponentAttribute attribute)
    {
        string member = $"{property.DeclaringType!.Name}.{property.Name}";
        if (!IsActor || property.IsDefined(typeof(UPropertyAttribute)))
        {
            throw new InvalidDataException($"[DefaultComponent] requires a [UClass] Actor and cannot be combined with [UProperty]: {member}.");
        }
        if (!ComponentTypes.CreationHeaders.TryGetValue(property.PropertyType, out var header))
        {
            if (!property.PropertyType.IsSubclassOf(typeof(UActorComponent)) ||
                !property.PropertyType.IsDefined(typeof(UClassAttribute), false))
                throw new InvalidDataException($"Unsupported default component type {property.PropertyType.Name} on {member}.");
            if (property.PropertyType.IsAbstract)
                throw new InvalidDataException($"A [DefaultComponent] requires a concrete component class on {member}.");
        }
        if (ReservedComponentNames.Contains(property.Name) || property.Name.Length > 1023 || property.Name == property.PropertyType.Name ||
            ComponentTypes.CreationHeaders.Keys.Any(t => property.Name == t.Name))
        {
            throw new InvalidDataException($"Reserved or invalid default component name {member}.");
        }
        if (property.GetMethod is not { IsPublic: true, IsStatic: false } ||
            property.SetMethod is not { IsPrivate: true } || property.GetIndexParameters().Length != 0 ||
            !property.GetMethod.IsDefined(typeof(CompilerGeneratedAttribute)) ||
            !property.SetMethod.IsDefined(typeof(CompilerGeneratedAttribute)) ||
            property.SetMethod.ReturnParameter.GetRequiredCustomModifiers().Contains(typeof(IsExternalInit)) ||
            new NullabilityInfoContext().Create(property).ReadState == NullabilityState.Nullable)
        {
            throw new InvalidDataException($"Expected a non-null public auto-property with a private setter on {member}.");
        }
        var component = new ScriptComponent(property, attribute.Parent, header, attribute.Root);
        if (component.IsRoot)
        {
            if (ActorBase != ScriptActorBase.Actor || ManagedBase != null)
                throw new InvalidDataException($"Root requires a direct subclass of AActor or AActor<TState> on {member}.");
            if (!component.IsScene || component.Parent != null)
                throw new InvalidDataException($"Root requires a scene component without Parent on {member}.");
            if (Components.Any(c => c.IsRoot))
                throw new InvalidDataException($"Only one default component can be the root on {property.DeclaringType!.FullName}.");
        }
        if (component.IsManaged) ObjectReferences.Add(property.PropertyType);
        Components.Add(component);
    }

    private void OrderDefaultComponents(StringBuilder shape, int inheritedCount)
    {
        if (Components.Count == inheritedCount) return;
        var byName = Components.ToDictionary(c => c.Name, StringComparer.Ordinal);
        var declarations = Components.GetRange(inheritedCount, Components.Count - inheritedCount);
        Components.RemoveRange(inheritedCount, declarations.Count);
        var visiting = new HashSet<string>();
        // The parent constructor has already created these attachment targets in its own slot order.
        var emitted = Components.Select(c => c.Name).ToHashSet(StringComparer.Ordinal);

        // Unparented scene components attach to the root even if it sorts after them.
        if (declarations.Find(c => c.IsRoot) is { } root) Visit(root);
        foreach (var component in declarations) Visit(component);

        void Visit(ScriptComponent component)
        {
            if (emitted.Contains(component.Name)) return;
            if (!visiting.Add(component.Name))
            {
                throw new InvalidDataException($"Default component attachment cycle at {component.Name}.");
            }
            if (component.Parent != null)
            {
                if (!component.IsScene)
                {
                    throw new InvalidDataException($"Only scene components can specify Parent on {component.Name}.");
                }
                if (!byName.TryGetValue(component.Parent, out var parent))
                {
                    throw new InvalidDataException($"Unknown default component parent '{component.Parent}' on {component.Name}.");
                }
                if (!parent.IsScene)
                {
                    throw new InvalidDataException($"Default component parent {parent.Name} must be a scene component on {component.Name}.");
                }
                Visit(parent);
            }
            visiting.Remove(component.Name);
            emitted.Add(component.Name);
            Components.Add(component);
            shape.Append("|component:").Append(component.NativeType).Append(':').Append(component.Name)
                .Append(':').Append(component.Parent);
            if (component.IsRoot) shape.Append("|root");
            if (component.IsManaged)
                shape.Append(component.IsScene ? "|managed-scene:" : "|managed-component:").Append(component.Property.PropertyType.FullName);
        }
    }
}
