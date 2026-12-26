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
            static (node, _) => node is MethodDeclarationSyntax hook && hook.Modifiers.Any(SyntaxKind.OverrideKeyword) ||
                node is PropertyDeclarationSyntax or MethodDeclarationSyntax &&
                node is MemberDeclarationSyntax { AttributeLists.Count: > 0 } member &&
                (node is MethodDeclarationSyntax || member.Modifiers.Any(SyntaxKind.PartialKeyword)),
            static (source, token) => source.SemanticModel.GetDeclaredSymbol(source.Node, token));
        context.RegisterSourceOutput(declarations, Emit);
        var classes = context.SyntaxProvider.ForAttributeWithMetadataName("Orbit.Contracts.UClassAttribute",
            static (node, _) => node is ClassDeclarationSyntax,
            static (item, _) => (INamedTypeSymbol)item.TargetSymbol);
        context.RegisterSourceOutput(classes, ValidateInheritance);
        var widgets = context.SyntaxProvider.ForAttributeWithMetadataName(BindWidget,
            static (node, _) => node is PropertyDeclarationSyntax or IndexerDeclarationSyntax,
            static (item, _) => (IPropertySymbol)item.TargetSymbol);
        context.RegisterSourceOutput(widgets, EmitBoundWidget);
        var components = context.SyntaxProvider.ForAttributeWithMetadataName(BindComponent,
            static (node, _) => node is PropertyDeclarationSyntax or IndexerDeclarationSyntax,
            static (item, _) => (IPropertySymbol)item.TargetSymbol);
        context.RegisterSourceOutput(components, EmitBoundComponent);
        var proxies = context.SyntaxProvider.ForAttributeWithMetadataName(ProxyAttribute,
            static (node, _) => node is TypeDeclarationSyntax,
            static (item, _) => (INamedTypeSymbol)item.TargetSymbol);
        context.RegisterSourceOutput(proxies, EmitProxy);
        var members = context.SyntaxProvider.ForAttributeWithMetadataName(MemberAttribute,
            static (node, _) => node is MemberDeclarationSyntax,
            static (item, _) => item.TargetSymbol);
        context.RegisterSourceOutput(members, static (source, member) =>
        {
            if (!member.ContainingType.GetAttributes().Any(a => a.AttributeClass?.ToDisplayString() == ProxyAttribute))
                Error(source, member, "Declare [BlueprintMember] on a [BlueprintProxy] class.");
        });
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
        if (member is IMethodSymbol { OverriddenMethod: { } parentMethod } &&
            parentMethod.ContainingAssembly.Name == "Orbit.Bindings" &&
            parentMethod.GetAttributes().FirstOrDefault(a => a.AttributeClass?.ToDisplayString() == "Orbit.Bindings.NativeHookAttribute") is { } hook)
        {
            if (attributes.Length != 0)
            {
                Error(context, member, "An engine override already has a UE declaration. Remove the binding attribute.");
                return;
            }
            attributes = [hook];
        }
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
        // Interface methods declare contracts. The implementing class owns the callable thunk.
        if (member.ContainingType.TypeKind == TypeKind.Interface && IsScriptInterface(member.ContainingType)) return;

        if (member is IMethodSymbol callable && (callable.IsVirtual || callable.IsAbstract || callable.IsOverride) &&
            HasClassAttribute(member.ContainingType))
        {
            if (callable.IsPartialDefinition)
            {
                Error(context, member, "Keep partial events and delegates non-virtual. Override the _Implementation method of a BlueprintNativeEvent.");
                return;
            }
            // The original declaration owns the UE slot and the thunk that dispatches virtually.
            for (var parent = callable.OverriddenMethod; parent != null; parent = parent.OverriddenMethod)
            {
                if (!parent.GetAttributes().Any(IsFunctionAttribute)) continue;
                Error(context, member, "The base method already declares [UFunction]. Use override without a binding attribute.");
                return;
            }
        }
        if (member is IMethodSymbol ordinary && !ordinary.IsPartialDefinition && !UsesFrame(ordinary) &&
            !IsRpc(attribute) && !Flag(attribute, "Reliable"))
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
            string? accessor = WeakAccessor(property.Type) ?? Accessor(property.Type);
            if ((!Flag(attribute, "BlueprintReadWrite") && !Flag(attribute, "VisibleInstanceOnly") && !IsReplicated(attribute)) ||
                accessor == null ||
                property.GetMethod?.DeclaredAccessibility != Accessibility.Public ||
                property.SetMethod is not { DeclaredAccessibility: Accessibility.Public, IsInitOnly: false })
            {
                Error(context, member, "Expected a public partial BlueprintReadWrite, VisibleInstanceOnly or replicated property with get and set. Use a supported scalar, object reference, enum, struct or non-null UE container.");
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
            // FastArray values are server snapshots. A reflected live view would bypass dirty tracking.
            bool fast = attribute.NamedArguments.Any(a => a.Key == "FastArrayKey" && a.Value.Value is string);
            if (!fast && ContainerSignature(property.Type, live: true) is { } view)
            {
                string viewName = LiveName(context, property);
                source += $$"""


                    public global::Orbit.Bindings.Live{{view}} {{viewName}}
                    {
                        get { return base.Open{{view}}(nameof(this.{{name}})); }
                    }
                """;
            }
            else if (!fast && StructView(property.Type) is { } structView)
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

    private static bool HasClassAttribute(INamedTypeSymbol type) =>
        type.GetAttributes().Any(a => a.AttributeClass?.ToDisplayString() == "Orbit.Contracts.UClassAttribute");

    private static bool IsScriptInterface(INamedTypeSymbol type) =>
        type.GetAttributes().Any(a => a.AttributeClass?.ToDisplayString() == "Orbit.Contracts.UInterfaceAttribute");

    private static string? InterfaceAccessor(ITypeSymbol type) =>
        type is INamedTypeSymbol { MetadataName: "TScriptInterface`1", TypeArguments: [INamedTypeSymbol
            { TypeKind: TypeKind.Interface, IsGenericType: false, NullableAnnotation: not NullableAnnotation.Annotated } contract] } wrapper &&
        wrapper.ContainingNamespace.ToDisplayString() == "Orbit.Bindings" && IsScriptInterface(contract)
            ? $"Interface<{TypeName(contract)}>" : null;

    private static bool IsRpc(AttributeData attribute) =>
        Flag(attribute, "Server") || Flag(attribute, "Client") || Flag(attribute, "NetMulticast");

    private static bool IsReplicated(AttributeData attribute) => Flag(attribute, "Replicated") ||
        attribute.NamedArguments.Any(pair => pair.Key == "ReplicatedUsing" && pair.Value.Value is string);

    private static bool NativeObjectRoot(INamedTypeSymbol type) =>
        type.ContainingAssembly.Name == "Orbit.Bindings" &&
        type.GetAttributes().Any(a => a.AttributeClass?.ToDisplayString() == "Orbit.Bindings.NativeObjectBaseAttribute");

    private static bool NativeActorRoot(INamedTypeSymbol type) =>
        type.ContainingAssembly.Name == "Orbit.Bindings" &&
        type.GetAttributes().Any(a => a.AttributeClass?.ToDisplayString() == "Orbit.Bindings.NativeActorBaseAttribute");

    private static bool IsBindingRoot(INamedTypeSymbol type) =>
        type.ContainingType == null && (NativeObjectRoot(type) || NativeActorRoot(type) ||
        type.ContainingNamespace.ToDisplayString() == "Orbit.Bindings" && type.MetadataName is "UObject" or "AActor" or "AActor`1" or "APawn" or "ACharacter" or "APlayerController"
            or "UActorComponent" or "USceneComponent");

    // Every project class in the chain, including an abstract base, must declare [UClass].
    private static string? ManagedRoot(INamedTypeSymbol type) => ManagedRoot(type, out _);

    private static string? ManagedRoot(INamedTypeSymbol type, out bool nativeObject)
    {
        nativeObject = false;
        for (var current = type;
             current is { TypeKind: TypeKind.Class, IsGenericType: false, ContainingType: null,
                 DeclaredAccessibility: Accessibility.Public };
             current = current.BaseType)
        {
            if (!HasClassAttribute(current)) return null;
            if (current.BaseType is { } root && IsBindingRoot(root))
            {
                nativeObject = NativeObjectRoot(root);
                return nativeObject ? "UObject" : root.MetadataName;
            }
        }
        return null;
    }

    // An unannotated 'new' member can hide an inherited UE slot too. Inspect the class
    // declarations here, including members that never request generated C# accessors.
    private static void ValidateInheritance(SourceProductionContext context, INamedTypeSymbol type)
    {
        var root = ManagedRoot(type, out bool nativeObject);
        if (IsComponentRoot(root))
            ValidateComponentClass(context, type);
        if (type.IsAbstract && type.GetAttributes().Any(a =>
                a.AttributeClass?.ToDisplayString() == "Orbit.Contracts.UClassAttribute" &&
                (Flag(a, "DefaultPawn") || Flag(a, "DefaultPlayerController"))))
            Error(context, type, "Select a concrete [UClass] as the default pawn or player controller.");
        foreach (var property in type.GetMembers().OfType<IPropertySymbol>())
        {
            foreach (var attribute in property.GetAttributes().Where(a => a.AttributeClass?.ToDisplayString() is
                "Orbit.Contracts.UPropertyAttribute" or "Orbit.Contracts.OrbitPropertyAttribute"))
            {
                if (IsReplicated(attribute))
                {
                    if (!property.IsPartialDefinition || root == null || nativeObject)
                        Error(context, property, "Replicated properties require a public partial property on a [UClass] Actor, component or managed UObject subobject.");
                }
                else if (attribute.NamedArguments.Any(p => p.Key == "Condition" && p.Value.Value is int value && value != 0))
                    Error(context, property, "Condition requires Replicated or ReplicatedUsing.");
            }
            if ((property.IsVirtual || property.IsAbstract || property.IsOverride) && IsReflectedMember(property))
                Error(context, property, "Declare the reflected property once on its owning class, without virtual or override.");
            ValidateComponentProperty(context, property, root);
        }
        for (var parent = type.BaseType; parent != null && !IsBindingRoot(parent); parent = parent.BaseType)
        {
            if (!HasClassAttribute(parent))
            {
                Error(context, type, $"Unsupported base {parent}. Derive from a supported binding root or a custom [UClass] base.");
                return;
            }
            foreach (var original in parent.GetMembers())
            {
                if (original.IsImplicitlyDeclared || original is not (IMethodSymbol or IPropertySymbol)) continue;
                var declarations = type.GetMembers(original.Name);
                if (declarations.IsEmpty || !IsReflectedMember(original)) continue;
                foreach (var member in declarations)
                {
                    if (member.IsImplicitlyDeclared || Overrides(member, original)) continue;
                    Error(context, member, $"This declaration hides the inherited UE member {parent.Name}.{original.Name}.");
                }
            }
        }
    }

    private static bool IsReflectedMember(ISymbol member)
    {
        if (member.GetAttributes().Any(a => IsFunctionAttribute(a) || a.AttributeClass?.ToDisplayString() is
            "Orbit.Contracts.UPropertyAttribute" or "Orbit.Contracts.OrbitPropertyAttribute" or
            "Orbit.Contracts.DefaultComponentAttribute" or "Orbit.Bindings.ActorClassPropertyAttribute" or BindWidget or BindComponent))
            return true;
        const string suffix = "_Implementation";
        return member is IMethodSymbol && member.Name.EndsWith(suffix, StringComparison.Ordinal) &&
            member.ContainingType.GetMembers(member.Name[..^suffix.Length]).Any(eventMethod =>
                eventMethod.GetAttributes().Any(a => IsFunctionAttribute(a) && (Flag(a, "BlueprintNativeEvent") || IsRpc(a))));
    }

    private static bool Overrides(ISymbol member, ISymbol original)
    {
        if (member is not IMethodSymbol method || original is not IMethodSymbol inherited ||
            !SymbolEqualityComparer.Default.Equals(method.ReturnType, inherited.ReturnType)) return false;
        for (var parent = method.OverriddenMethod; parent != null; parent = parent.OverriddenMethod)
            if (SymbolEqualityComparer.Default.Equals(parent, original)) return true;
        return false;
    }

    private static string? ReferenceAccessor(ITypeSymbol type, bool container = false)
    {
        if (type is not INamedTypeSymbol { NullableAnnotation: NullableAnnotation.Annotated } reference)
            return null;
        if (IsBindingRoot(reference))
        {
            return reference.MetadataName switch
            {
                "AActor" => "ActorReference",
                "UObject" => "ObjectReference",
                _ => null
            };
        }

        var root = ManagedRoot(reference);
        if (root == null) return null;
        // Typed Actor and component references resolve the script in the active game version.
        string target = TypeName(reference.WithNullableAnnotation(NullableAnnotation.NotAnnotated));
        if (IsComponentRoot(root)) return $"ComponentReference<{target}>";
        if (root != "UObject") return $"ActorReference<{target}>";
        return container ? $"ObjectReference<{target}>" : "ObjectReference";
    }

    private static string ReadCast(ITypeSymbol type, string accessor) =>
        accessor == "EnumByte" || (accessor == "ObjectReference" && type is INamedTypeSymbol named && !IsBindingRoot(named))
            ? $"({TypeName(type)})" : "";

    private static string? PointerAccessor(ITypeSymbol type)
    {
        if (type is not INamedTypeSymbol { TypeArguments: [INamedTypeSymbol target] } selector ||
            selector.ContainingNamespace.ToDisplayString() != "Orbit.Bindings" || target.IsGenericType ||
            target.NullableAnnotation == NullableAnnotation.Annotated)
            return null;
        string? accessor = selector.MetadataName switch
        {
            "TSubclassOf`1" => "Class",
            "TSoftObjectPtr`1" => "SoftObject",
            "TSoftClassPtr`1" => "SoftClass",
            _ => null
        };
        if (accessor == null) return null;
        bool asset = accessor != "Class" && target.ContainingNamespace.ToDisplayString() == "Orbit.Bindings" &&
            target.MetadataName is "UDataAsset" or "UPrimaryDataAsset" or "UDataTable" or "UPhysicalMaterial" or
                "UStaticMesh" or "UTexture" or "UTexture2D" or "UMaterialInterface" or "UMaterial" or "USoundBase";
        if (!asset && (!IsBindingRoot(target) || NativeActorRoot(target)) && ManagedRoot(target) == null) return null;
        return $"{accessor}<{TypeName(target)}>";
    }

    // UHT allows a weak member, but a Blueprint parameter must use a regular object pin.
    private static string? WeakAccessor(ITypeSymbol type)
    {
        if (type is not INamedTypeSymbol { MetadataName: "TWeakObjectPtr`1", TypeArguments: [INamedTypeSymbol target] } selector ||
            selector.ContainingNamespace.ToDisplayString() != "Orbit.Bindings" || target.IsGenericType ||
            target.NullableAnnotation == NullableAnnotation.Annotated) return null;
        if (IsBindingRoot(target) ? target.Name is not ("AActor" or "UObject" or "UActorComponent" or "USceneComponent")
            : ManagedRoot(target) == null) return null;
        return $"Weak<{TypeName(target)}>";
    }

    private static string? Accessor(ITypeSymbol type)
    {
        if (type.SpecialType == SpecialType.System_Double) return "Double";
        if (Interop.FrameCodec.FromManaged(type.ToDisplayString()) is { Kind: > 0 } codec)
            return codec.Accessor;
        if (type.NullableAnnotation == NullableAnnotation.Annotated)
            return ReferenceAccessor(type);
        if (type is INamedTypeSymbol { EnumUnderlyingType.SpecialType: SpecialType.System_Byte } &&
            type.GetAttributes().Any(a => a.AttributeClass?.ToDisplayString() == "Orbit.Contracts.UEnumAttribute"))
            return "EnumByte";
        if (LiteralCodec(type) is { } literal)
            return $"Literal<{TypeName(type)}, {literal}>";
        return InterfaceAccessor(type) ?? PointerAccessor(type) ?? StructAccessor(type) ?? ContainerAccessor(type);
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
