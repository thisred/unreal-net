using System.Reflection;
using System.Runtime.CompilerServices;
using System.Text;
using Orbit.Bindings;

namespace Orbit.Contracts;

internal sealed record ScriptBoundComponent(PropertyInfo Property, string Name, string ClassPath, bool Optional)
{
    internal string Metadata => (Optional ? "?" : "") + Name + ":" + ClassPath;
}

internal sealed record ScriptComponent(PropertyInfo Property, string? Parent, string? Header, bool IsRoot)
{
    internal ScriptOverrides? CameraDefaults { get; init; }
    internal string Name => Property.Name;
    internal string NativeType => Property.PropertyType.Name;
    internal bool IsScene => Property.PropertyType.IsAssignableTo(typeof(USceneComponent));
    // A managed class is emitted in the same header as its owner.
    internal bool IsManaged => Header == null;
}

internal sealed partial class ScriptSurface
{
    internal List<ScriptComponent> Components { get; } = [];
    internal List<ScriptBoundComponent> BoundComponents { get; } = [];
    internal Type? RequiredOwner { get; }
    internal List<(PropertyInfo Property, string BaseType)> ActorClasses { get; } = [];

    private Type? ResolveRequiredOwner(Type type, ScriptSurface? parent)
    {
        if (type.GetCustomAttribute<RequiresOwnerAttribute>(inherit: false) is not { } constraint)
            return parent?.RequiredOwner;
        Type owner = constraint.OwnerType;
        if (!IsComponent || owner == null || !owner.IsSubclassOf(typeof(AActor)) || owner.IsGenericType ||
            !owner.IsDefined(typeof(UClassAttribute), false) || owner.Assembly != type.Assembly)
            throw new InvalidDataException($"[RequiresOwner] requires a component and a project [UClass] actor on {type.FullName}.");
        if (parent?.RequiredOwner is { } inherited && !owner.IsAssignableTo(inherited))
            throw new InvalidDataException($"[RequiresOwner] on {type.FullName} must preserve or narrow {inherited.FullName}.");
        // This is a native class dependency, not a default subobject. A legal owner can itself
        // declare this component, so do not recursively build its surface here.
        ObjectReferences.Add(owner);
        return owner;
    }

    private void AddBoundComponent(PropertyInfo property, BindComponentAttribute binding)
    {
        string member = $"{property.DeclaringType!.Name}.{property.Name}";
        if (!IsActor || property.IsDefined(typeof(UPropertyAttribute)) || property.IsDefined(typeof(BindWidgetAttribute)) ||
            property.IsDefined(typeof(DefaultComponentAttribute)) || property.IsDefined(typeof(ActorClassPropertyAttribute)))
            throw new InvalidDataException($"Use [BindComponent] alone on a [UClass] Actor property: {member}.");
        Type type = property.PropertyType;
        if (!type.IsAssignableTo(typeof(UActorComponent)) || type.Assembly != typeof(UActorComponent).Assembly ||
            ComponentTypes.ClassPaths.FirstOrDefault(path => path.EndsWith("." + type.Name[1..], StringComparison.Ordinal)) is not { } path)
            throw new InvalidDataException($"Unsupported [BindComponent] type on {member}. Use a native component proxy.");
        if (property.GetMethod is not { IsPublic: true, IsStatic: false } || property.SetMethod != null ||
            property.GetIndexParameters().Length != 0 || !property.IsDefined(typeof(GeneratedBindingAttribute)))
            throw new InvalidDataException($"Expected a public get-only partial [BindComponent] property on {member}.");
        var state = new NullabilityInfoContext().Create(property).ReadState;
        if (state != (binding.Optional ? NullabilityState.Nullable : NullabilityState.NotNull))
            throw new InvalidDataException($"Only [BindComponent(Optional = true)] properties must be nullable: {member}.");
        string name = binding.Name ?? property.Name;
        if (name.Length is 0 or >= 1024 || name.Equals("None", StringComparison.OrdinalIgnoreCase) ||
            name.Any(c => !char.IsLetterOrDigit(c) && c is not ('_' or '-')) ||
            BoundComponents.Any(c => c.Name.Equals(name, StringComparison.OrdinalIgnoreCase)))
            throw new InvalidDataException($"Invalid or duplicate [BindComponent] name '{name}' on {member}.");
        BoundComponents.Add(new(property, name, path, binding.Optional));
    }

    private void ReserveComponentMembers(HashSet<string> names)
    {
        names.UnionWith(["OrbitComponentType", "OrbitRequiredOwner", "OrbitComponent", "ScriptName", "IsScriptBound", "GetManagedOwner",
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
            if (property.PropertyType.GetCustomAttribute<RequiresOwnerAttribute>(inherit: true) is { } required &&
                !property.DeclaringType.IsAssignableTo(required.OwnerType))
                throw new InvalidDataException($"[DefaultComponent] {member} violates [RequiresOwner] on {property.PropertyType.Name}.");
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
        var camera = property.CustomAttributes.FirstOrDefault(a => a.AttributeType == typeof(CameraDefaultsAttribute));
        var component = new ScriptComponent(property, attribute.Parent, header, attribute.Root)
        {
            CameraDefaults = camera == null ? null : ScriptOverrides.Read(camera, member)
        };
        if (component.IsRoot)
        {
            if (ActorBase != ScriptActorBase.Actor || ManagedBase != null || NativeActorRoot != null)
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
            component.CameraDefaults?.AppendTo(shape, "camera-defaults");
            if (component.IsManaged)
                shape.Append(component.IsScene ? "|managed-scene:" : "|managed-component:").Append(component.Property.PropertyType.FullName);
        }
    }
}
