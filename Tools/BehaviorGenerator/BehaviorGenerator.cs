using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;

namespace Orbit.BehaviorGenerator;

[Generator(LanguageNames.CSharp)]
public sealed partial class BehaviorGenerator : IIncrementalGenerator
{
    private static readonly DiagnosticDescriptor InvalidMember = new(
        "ORBIT001", "Invalid partial Blueprint member", "{0}: {1}", "Orbit", DiagnosticSeverity.Error, true);

    public void Initialize(IncrementalGeneratorInitializationContext context)
    {
        var declarations = context.SyntaxProvider.CreateSyntaxProvider(
            static (node, _) => node is PropertyDeclarationSyntax or MethodDeclarationSyntax &&
                node is MemberDeclarationSyntax { AttributeLists.Count: > 0 } member &&
                (node is MethodDeclarationSyntax || member.Modifiers.Any(SyntaxKind.PartialKeyword)),
            static (source, token) => source.SemanticModel.GetDeclaredSymbol(source.Node, token));
        context.RegisterSourceOutput(declarations, Emit);
        var structures = context.SyntaxProvider.ForAttributeWithMetadataName("Orbit.Contracts.UStructAttribute",
            static (node, _) => node is TypeDeclarationSyntax,
            static (item, _) => (INamedTypeSymbol)item.TargetSymbol);
        context.RegisterSourceOutput(structures, EmitStructCodec);
    }

    private static void Emit(SourceProductionContext context, ISymbol? member)
    {
        if (member is not (IPropertySymbol { IsPartialDefinition: true } or IMethodSymbol))
        {
            return;
        }
        var attributes = member.GetAttributes().Where(a => IsFunctionAttribute(a) ||
            a.AttributeClass?.ToDisplayString() is "Orbit.Contracts.UPropertyAttribute" or "Orbit.Contracts.OrbitPropertyAttribute").ToArray();
        if (attributes.Length == 0)
        {
            return;
        }
        if (attributes.Length != 1)
        {
            Error(context, member, "Use a single binding attribute per member.");
            return;
        }
        var attribute = attributes[0];

        if ((member.IsVirtual || member.IsAbstract || member.IsOverride) && IsManagedObject(member.ContainingType))
        {
            if (member is IPropertySymbol)
            {
                Error(context, member, "Declare the reflected property once on its owning class, without virtual or override.");
                return;
            }
            if (member is IMethodSymbol { IsPartialDefinition: true })
            {
                Error(context, member, "Keep partial events and delegates non-virtual. Override the _Implementation method of a BlueprintNativeEvent.");
                return;
            }
            // The original declaration owns the UE slot and the thunk that dispatches virtually.
            for (var parent = ((IMethodSymbol)member).OverriddenMethod; parent != null; parent = parent.OverriddenMethod)
            {
                if (!parent.GetAttributes().Any(IsFunctionAttribute)) continue;
                Error(context, member, "The base method already declares [UFunction]. Use override without a binding attribute.");
                return;
            }
        }
        if (member is IMethodSymbol ordinary && !ordinary.IsPartialDefinition && !UsesFrame(ordinary))
        {
            return;
        }
        var type = member.ContainingType;
        if (type.TypeKind != TypeKind.Class || type.IsRecord || type.ContainingType != null || type.IsGenericType ||
            type.DeclaredAccessibility != Accessibility.Public || type.ContainingNamespace.IsGlobalNamespace ||
            member.IsStatic || member.DeclaredAccessibility != Accessibility.Public)
        {
            Error(context, member, "Expected a public instance member on a public, non-generic top-level class in a namespace.");
            return;
        }

        string name = Escape(member.Name);
        string source;
        string suffix;
        if (member is IPropertySymbol property)
        {
            string? accessor = Accessor(property.Type);
            if ((!Flag(attribute, "BlueprintReadWrite") && !Flag(attribute, "VisibleInstanceOnly")) || accessor == null ||
                property.GetMethod?.DeclaredAccessibility != Accessibility.Public ||
                property.SetMethod is not { DeclaredAccessibility: Accessibility.Public, IsInitOnly: false })
            {
                Error(context, member, "Expected a public partial BlueprintReadWrite or VisibleInstanceOnly property with get and set. Use a supported scalar, object reference, enum, struct or non-null UE container.");
                return;
            }
            suffix = "Property";
            string declaration = TypeName(property.Type);
            string cast = ReadCast(property.Type, accessor);
            string assigned = accessor == "EnumByte" ? "(byte)value" : "value";
            source = $$"""
                public partial {{declaration}} {{name}}
                    {
                        get { return {{cast}}this.Read{{accessor}}(nameof(this.{{name}})); }
                        set { this.Write{{accessor}}(nameof(this.{{name}}), {{assigned}}); }
                    }
                """;
            if (ContainerSignature(property.Type, live: true) is { } view)
            {
                string viewName = LiveName(context, property);
                source += $$"""


                    public global::Orbit.Bindings.Live{{view}} {{viewName}}
                    {
                        get { return base.Open{{view}}(nameof(this.{{name}})); }
                    }
                """;
            }
            else if (StructView(property.Type) is { } structView)
            {
                string viewName = LiveName(context, property);
                source += $$"""


                    public {{structView}} {{viewName}}
                    {
                        get { return new {{structView}}(base.OpenPath(nameof(this.{{name}}))); }
                    }
                """;
            }
        }
        else
        {
            var method = (IMethodSymbol)member;
            if (!TryEmitFunction(method, attribute, context, out source))
            {
                return;
            }
            suffix = $"Call{method.Parameters.Length}_{member.Locations[0].SourceSpan.Start}";
        }
        context.AddSource($"{type}.{member.Name}.{suffix}.g.cs", $$"""
            // <auto-generated/>
            #nullable enable
            namespace {{type.ContainingNamespace}};

            public partial class {{Escape(type.Name)}}
            {
                [global::Orbit.Contracts.GeneratedBinding]
                {{source}}
            }
            """);
    }

    private static bool IsFunctionAttribute(AttributeData attribute) => attribute.AttributeClass?.ToDisplayString() is
        "Orbit.Contracts.UFunctionAttribute" or "Orbit.Contracts.OrbitFunctionAttribute" or "Orbit.Contracts.UDelegateAttribute";

    private static bool IsManagedObject(ITypeSymbol type)
    {
        // Each reflected class, including an abstract base, must own its [UClass] declaration.
        for (var current = type as INamedTypeSymbol;
             current is { TypeKind: TypeKind.Class, IsGenericType: false, ContainingType: null,
                 DeclaredAccessibility: Accessibility.Public };
             current = current.BaseType)
        {
            if (!current.GetAttributes().Any(a => a.AttributeClass?.ToDisplayString() == "Orbit.Contracts.UClassAttribute"))
                return false;
            if (current.BaseType?.ToDisplayString() == "Orbit.Bindings.UObject")
                return true;
        }
        return false;
    }

    private static string? ReferenceAccessor(ITypeSymbol type)
    {
        if (type.NullableAnnotation != NullableAnnotation.Annotated) return null;
        return type.WithNullableAnnotation(NullableAnnotation.NotAnnotated).ToDisplayString() switch
        {
            "Orbit.Bindings.AActor" => "ActorReference",
            "Orbit.Bindings.UObject" => "ObjectReference",
            _ when IsManagedObject(type) => "ObjectReference",
            _ => null
        };
    }

    private static string ReadCast(ITypeSymbol type, string accessor) =>
        accessor == "EnumByte" || (accessor == "ObjectReference" && IsManagedObject(type)) ? $"({TypeName(type)})" : "";

    private static string? Accessor(ITypeSymbol type)
    {
        if (type.NullableAnnotation == NullableAnnotation.Annotated)
        {
            return ReferenceAccessor(type);
        }
        if (type is IArrayTypeSymbol { IsSZArray: true, ElementType.SpecialType: SpecialType.System_Int32 })
        {
            return "IntArray";
        }
        if (type is INamedTypeSymbol { EnumUnderlyingType.SpecialType: SpecialType.System_Byte } &&
            type.GetAttributes().Any(a => a.AttributeClass?.ToDisplayString() == "Orbit.Contracts.UEnumAttribute"))
        {
            return "EnumByte";
        }
        return type.SpecialType switch
        {
            SpecialType.System_Int32 => "Int32",
            SpecialType.System_Single => "Single",
            SpecialType.System_Boolean => "Boolean",
            SpecialType.System_String => "String",
            _ when type.ToDisplayString() == "System.Collections.Generic.Dictionary<int, int>" => "IntMap",
            _ when type.ToDisplayString() == "System.Collections.Generic.HashSet<int>" => "IntSet",
            _ when type.ToDisplayString() == "Orbit.Bindings.FVector" => "LiveVector",
            _ => StructAccessor(type) ?? ContainerAccessor(type)
        };
    }

    private static bool Flag(AttributeData attribute, string name)
    {
        return attribute.NamedArguments.Any(pair => pair.Key == name && pair.Value.Value is true);
    }

    private static string Escape(string identifier)
    {
        return SyntaxFacts.GetKeywordKind(identifier) == SyntaxKind.None ? identifier : "@" + identifier;
    }

    private static void Error(SourceProductionContext context, ISymbol member, string reason)
    {
        context.ReportDiagnostic(Diagnostic.Create(InvalidMember, member.Locations.FirstOrDefault(), member.Name, reason));
    }
}
