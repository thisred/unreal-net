using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;

namespace Orbit.BehaviorGenerator;

[Generator(LanguageNames.CSharp)]
public sealed class BehaviorGenerator : IIncrementalGenerator
{
    private static readonly DiagnosticDescriptor InvalidMember = new(
        "ORBIT001", "Invalid partial Blueprint member", "{0}: {1}", "Orbit", DiagnosticSeverity.Error, true);

    public void Initialize(IncrementalGeneratorInitializationContext context)
    {
        var declarations = context.SyntaxProvider.CreateSyntaxProvider(
            static (node, _) => node is PropertyDeclarationSyntax or MethodDeclarationSyntax &&
                node is MemberDeclarationSyntax { AttributeLists.Count: > 0 } member &&
                member.Modifiers.Any(SyntaxKind.PartialKeyword),
            static (source, token) => source.SemanticModel.GetDeclaredSymbol(source.Node, token));
        context.RegisterSourceOutput(declarations, Emit);
    }

    private static void Emit(SourceProductionContext context, ISymbol? member)
    {
        if (member is not (IPropertySymbol { IsPartialDefinition: true } or IMethodSymbol { IsPartialDefinition: true }))
        {
            return;
        }
        var attributes = member.GetAttributes().Where(a => a.AttributeClass?.ToDisplayString() is
            "Orbit.Contracts.UPropertyAttribute" or "Orbit.Contracts.OrbitPropertyAttribute" or
            "Orbit.Contracts.UFunctionAttribute" or "Orbit.Contracts.OrbitFunctionAttribute" or "Orbit.Contracts.UDelegateAttribute").ToArray();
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
            if (!Flag(attribute, "BlueprintReadWrite") || accessor == null ||
                property.GetMethod?.DeclaredAccessibility != Accessibility.Public ||
                property.SetMethod is not { DeclaredAccessibility: Accessibility.Public, IsInitOnly: false })
            {
                Error(context, member, "Expected a public partial BlueprintReadWrite property with get and set. Supported types are int, float, bool, string, int[], FVector, AActor? and byte enums marked [UEnum].");
                return;
            }
            suffix = "Property";
            string declaration = property.Type.ToDisplayString(SymbolDisplayFormat.FullyQualifiedFormat
                .WithMiscellaneousOptions(SymbolDisplayMiscellaneousOptions.IncludeNullableReferenceTypeModifier |
                    SymbolDisplayMiscellaneousOptions.EscapeKeywordIdentifiers | SymbolDisplayMiscellaneousOptions.UseSpecialTypes));
            string cast = accessor == "EnumByte" ? $"({declaration})" : "";
            string assigned = accessor == "EnumByte" ? "(byte)value" : "value";
            source = $$"""
                public partial {{declaration}} {{name}}
                    {
                        get { return {{cast}}this.Read{{accessor}}(nameof({{name}})); }
                        set { this.Write{{accessor}}(nameof({{name}}), {{assigned}}); }
                    }
                """;
        }
        else
        {
            var method = (IMethodSymbol)member;
            bool multicast = attribute.AttributeClass?.ToDisplayString() == "Orbit.Contracts.UDelegateAttribute";
            bool native = Flag(attribute, "BlueprintNativeEvent");
            bool blueprint = Flag(attribute, "BlueprintImplementableEvent");
            if ((multicast ? native || blueprint || !method.ReturnsVoid : native == blueprint) ||
                method.ReturnType.SpecialType is not (SpecialType.System_Int32 or SpecialType.System_Void) ||
                method.RefKind != RefKind.None || method.IsGenericMethod || method.Parameters.Length > 1 ||
                method.Parameters.Any(p => p.RefKind != RefKind.None || p.Type.SpecialType != SpecialType.System_Int32))
            {
                Error(context, member, "Choose one Blueprint event kind or a void [UDelegate]. Use int or void with zero parameters or one int.");
                return;
            }
            string argument = method.Parameters.Length == 0 ? "0" : Escape(method.Parameters[0].Name);
            string parameter = method.Parameters.Length == 0 ? "" : "int " + argument;
            string result = method.ReturnsVoid ? "" : "return ";
            suffix = $"Event{method.Parameters.Length}";
            source = $$"""
                public partial {{method.ReturnType.ToDisplayString()}} {{name}}({{parameter}})
                    {
                        {{result}}this.InvokeBlueprint(nameof({{name}}), {{argument}});
                    }
                """;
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

    private static string? Accessor(ITypeSymbol type)
    {
        if (type.NullableAnnotation == NullableAnnotation.Annotated)
        {
            return type.WithNullableAnnotation(NullableAnnotation.NotAnnotated).ToDisplayString() == "Orbit.Bindings.AActor"
                ? "ActorReference" : null;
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
            _ when type.ToDisplayString() == "Orbit.Bindings.FVector" => "LiveVector",
            _ => null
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
