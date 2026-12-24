using Microsoft.CodeAnalysis;

namespace Orbit.BehaviorGenerator;

public sealed partial class BehaviorGenerator
{
    private const string DefaultComponent = "Orbit.Contracts.DefaultComponentAttribute";

    private static bool IsComponentRoot(string? name) => name is "UActorComponent" or "USceneComponent";

    private static void ValidateComponentClass(SourceProductionContext context, INamedTypeSymbol type)
    {
        if (type.Name.Length < 2 || type.Name[0] != 'U')
            Error(context, type, "Use a U-prefixed component class name.");
        if (type.GetAttributes().Any(a => a.AttributeClass?.ToDisplayString() is
                "Orbit.Contracts.OrbitScriptAttribute" or "Orbit.Bindings.ActorDefaultsAttribute" or
                "Orbit.Bindings.CharacterDefaultsAttribute" ||
                a.AttributeClass?.ToDisplayString() == "Orbit.Contracts.UClassAttribute" &&
                (Flag(a, "DefaultPawn") || Flag(a, "DefaultPlayerController"))))
            Error(context, type, "Declare the component with [UClass] and omit actor settings and [OrbitScript].");
    }

    private static string? ComponentRoot(ITypeSymbol type)
    {
        if (type is not INamedTypeSymbol named) return null;
        if (HasClassAttribute(named))
        {
            var root = ManagedRoot(named);
            return IsComponentRoot(root) ? root : null;
        }
        // Built-in component proxies can attach to and from custom scene components.
        // The exporter checks the engine-specific list of creatable proxies.
        for (var proxy = named; proxy?.ContainingNamespace.ToDisplayString() == "Orbit.Bindings"; proxy = proxy.BaseType)
            if (IsComponentRoot(proxy.MetadataName)) return proxy.MetadataName;
        return null;
    }

    private static void ValidateComponentProperty(SourceProductionContext context, IPropertySymbol property, string? ownerRoot)
    {
        var attributes = property.GetAttributes();
        if (IsComponentRoot(ownerRoot) && attributes.Any(a =>
                a.AttributeClass?.ToDisplayString() == "Orbit.Bindings.ActorClassPropertyAttribute"))
            Error(context, property, "Declare [ActorClassProperty] on a [UClass] Actor.");
        var attribute = attributes.FirstOrDefault(a => a.AttributeClass?.ToDisplayString() == DefaultComponent);
        bool bound = attributes.Any(a => a.AttributeClass?.ToDisplayString() is
            "Orbit.Contracts.UPropertyAttribute" or "Orbit.Contracts.OrbitPropertyAttribute");
        if (attribute == null)
        {
            if (bound && !property.IsPartialDefinition && property.Type is INamedTypeSymbol target &&
                IsComponentRoot(ManagedRoot(target)))
                Error(context, property, "Use a nullable partial [UProperty] for a live component reference or [DefaultComponent] to create the component on an Actor.");
            return;
        }
        if (ownerRoot is null or "UObject" || IsComponentRoot(ownerRoot) || bound)
        {
            Error(context, property, "Use [DefaultComponent] on a [UClass] Actor without [UProperty].");
            return;
        }
        var component = ComponentRoot(property.Type);
        if (component == null || property.Type.IsAbstract || property.NullableAnnotation == NullableAnnotation.Annotated ||
            property.IsStatic || property.IsIndexer || property.GetMethod?.DeclaredAccessibility != Accessibility.Public ||
            property.SetMethod is not { DeclaredAccessibility: Accessibility.Private, IsInitOnly: false })
        {
            Error(context, property, "Use a concrete, non-null component on a public instance property with a private setter.");
            return;
        }
        if (attribute.NamedArguments.FirstOrDefault(a => a.Key == "Parent").Value.Value is not string parent) return;
        if (component == "USceneComponent" && parent != property.Name)
        {
            for (var owner = property.ContainingType; owner != null && !IsBindingRoot(owner); owner = owner.BaseType)
                if (owner.GetMembers(parent).OfType<IPropertySymbol>().Any(p =>
                        p.GetAttributes().Any(a => a.AttributeClass?.ToDisplayString() == DefaultComponent) &&
                        ComponentRoot(p.Type) == "USceneComponent"))
                    return;
        }
        Error(context, property, "Parent must connect two distinct [DefaultComponent] scene components on the Actor.");
    }
}
