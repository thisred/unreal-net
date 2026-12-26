using System.Text;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;

namespace Orbit.BehaviorGenerator;

public sealed partial class BehaviorGenerator
{
    private const string ProxyAttribute = "Orbit.Bindings.BlueprintProxyAttribute";
    private const string MemberAttribute = "Orbit.Bindings.BlueprintMemberAttribute";

    private static bool IsProxyPath(string path)
    {
        bool script = path.StartsWith("/Script/", StringComparison.Ordinal);
        int dot = path.IndexOf('.');
        if (dot <= (script ? 8 : 6) || dot >= 1024 || path.Length - dot - 1 is 0 or >= 1024 ||
            path.LastIndexOf('.') != dot || path[dot - 1] == '/' || path.AsSpan(dot + 1).Contains('/') ||
            path.Contains("//", StringComparison.Ordinal) || path.Contains('\\') || path.Contains(':') ||
            path.Any(c => char.IsWhiteSpace(c) || char.IsControl(c))) return false;
        return script ? !path.AsSpan(8, dot - 8).Contains('/') :
            path.StartsWith("/Game/", StringComparison.Ordinal) && path.EndsWith("_C", StringComparison.Ordinal);
    }

    private static Interop.FrameCodec? ProxyCodec(ITypeSymbol type, bool nested = false)
    {
        var known = Interop.FrameCodec.FromManaged(type.ToDisplayString());
        if (nested && known is { Kind: 24 }) return Interop.FrameCodec.FromNative("class:" + known.Path);
        if (known != null) return known;
        if (type.ToDisplayString() == "Orbit.Bindings.DynamicDelegate") return Interop.FrameCodec.FromNative("delegate");
        if (InterfaceAccessor(type) is { } accessor && type is INamedTypeSymbol { TypeArguments: [var contract] } &&
            contract.Name.Length > 1 && contract.Name[0] == 'I')
            return new("TScriptInterface", TypeName(type), accessor, 28, Path: "/Script/OrbitBridge." + contract.Name[1..]);
        if (type.NullableAnnotation != NullableAnnotation.Annotated)
        {
            if (type.SpecialType == SpecialType.System_Double) return Interop.FrameCodec.FromNative("double");
            if (type.SpecialType == SpecialType.System_Int64) return Interop.FrameCodec.FromNative("int64");
            if (type.SpecialType == SpecialType.System_Byte) return Interop.FrameCodec.FromNative("uint8");
            if (type is INamedTypeSymbol { TypeArguments: [var target], Name: "TSubclassOf" or "TSoftClassPtr" or "TSoftObjectPtr" } wrapper &&
                wrapper.ContainingNamespace.ToDisplayString() == "Orbit.Bindings")
            {
                var prefix = wrapper.Name switch
                {
                    "TSubclassOf" => "class:",
                    "TSoftClassPtr" => "softclass:",
                    _ => "softobject:"
                };
                var path = target.ToDisplayString() switch
                {
                    "Orbit.Bindings.AActor" => "/Script/Engine.Actor",
                    "Orbit.Bindings.UObject" => "/Script/CoreUObject.Object",
                    "Orbit.Bindings.UActorComponent" => "/Script/Engine.ActorComponent",
                    "Orbit.Bindings.USceneComponent" => "/Script/Engine.SceneComponent",
                    _ => null
                };
                if (path != null) return Interop.FrameCodec.FromNative(prefix + path);
                var reference = NativeReference(target);
                if (reference?.ConstructorArguments is not [{ Value: string descriptor }]) return null;
                int separator = descriptor.IndexOf(':');
                if (separator <= 0 || descriptor[..separator] is not ("object" or "actor" or "component")) return null;
                return Interop.FrameCodec.FromNative(prefix + descriptor[(separator + 1)..],
                    _ => new(descriptor[..separator], IsManagedView(reference)));
            }
            if (type is IArrayTypeSymbol { Rank: 1 } array && ProxyCodec(array.ElementType, true) is { IsElement: true } item)
                return Interop.FrameCodec.ArrayOf(item);
            if (type is INamedTypeSymbol { IsGenericType: true } generic &&
                generic.ContainingNamespace.ToDisplayString() == "System.Collections.Generic")
            {
                var arguments = generic.TypeArguments;
                if (generic.Name == "HashSet" && arguments.Length == 1 && ProxyCodec(arguments[0]) is { IsKey: true } element)
                    return Interop.FrameCodec.SetOf(element);
                if (generic.Name == "Dictionary" && arguments.Length == 2 && ProxyCodec(arguments[0]) is { IsKey: true } key &&
                    ProxyCodec(arguments[1], true) is { IsElement: true } value)
                    return Interop.FrameCodec.MapOf(key, value);
            }
            if (!type.IsValueType) return null;
        }
        var attribute = NativeReference(type);
        if (attribute?.ConstructorArguments is not [{ Value: string native }]) return null;
        var codec = IsManagedView(attribute) && native.IndexOf(':') is int colon && colon > 0
            ? Interop.FrameCodec.FromNative(native, _ => new(native[..colon], true))
            : Interop.FrameCodec.FromNative(native);
        if (attribute.NamedArguments.FirstOrDefault(p => p.Key == "Layout").Value.Value is not string layout)
            return codec;
        return codec is { Kind: 32 } && layout.Length == 32 && layout.All(char.IsAsciiHexDigit)
            ? codec with { Path = native + ":layout=" + layout } : null;
    }

    private static AttributeData? NativeReference(ITypeSymbol type) => type.GetAttributes().FirstOrDefault(a =>
        a.AttributeClass?.ToDisplayString() == "Orbit.Bindings.NativeReferenceAttribute");

    private static bool IsManagedView(AttributeData attribute) =>
        attribute.NamedArguments.FirstOrDefault(p => p.Key == "ManagedView").Value.Value is true;

    private static int ProxyKind(ITypeSymbol type) => ProxyCodec(type)?.Kind ?? -1;

    private static void EmitProxy(SourceProductionContext context, INamedTypeSymbol type)
    {
        if (type.IsStatic || type.IsAbstract || type.IsRecord || type.IsGenericType || type.ContainingType != null ||
            type.ContainingNamespace.IsGlobalNamespace || type.DeclaredAccessibility != Accessibility.Public ||
            type.BaseType?.ToDisplayString() != "Orbit.Bindings.BlueprintProxy" || HasClassAttribute(type) ||
            type.InstanceConstructors.Any(c => !c.IsImplicitlyDeclared) ||
            !type.DeclaringSyntaxReferences.Any(r => r.GetSyntax() is ClassDeclarationSyntax c &&
                c.Modifiers.Any(SyntaxKind.PartialKeyword)))
        {
            Error(context, type, "Use a public top-level partial class derived directly from BlueprintProxy, without [UClass] or explicit constructors.");
            return;
        }
        var attribute = type.GetAttributes().First(a => a.AttributeClass?.ToDisplayString() == ProxyAttribute);
        if (attribute.ConstructorArguments is not [{ Value: string path }] || !IsProxyPath(path))
        {
            Error(context, type, "Expected a UE class path such as /Game/BP_Item.BP_Item_C or /Script/Engine.Actor.");
            return;
        }

        string owner = Escape(type.Name);
        string literal = SymbolDisplay.FormatLiteral(path, true);
        var code = new StringBuilder();
        code.AppendLine("// <auto-generated/>");
        code.AppendLine("#nullable enable");
        code.AppendLine($"namespace {type.ContainingNamespace};");
        string[] targets = ["AActor", "UActorComponent", "UObject"];
        if (NativeReference(type) is { } reference && IsManagedView(reference))
        {
            string descriptor = reference.ConstructorArguments[0].Value as string ?? "";
            if (descriptor == "actor:" + path) targets = ["AActor"];
            else if (descriptor == "object:" + path) targets = ["UObject"];
            else if (descriptor == "component:" + path) targets = ["UActorComponent"];
            else
            {
                Error(context, type, "Managed view descriptor must name its reflected actor, object or component class.");
                return;
            }
        }
        string View(string target) => $"global::Orbit.Bindings.INativeView<{owner}, global::Orbit.Bindings.{target}>";
        code.AppendLine($"public partial class {owner} : {string.Join(", ", targets.Select(View))}");
        code.AppendLine("{");
        foreach (string target in targets)
        {
            code.AppendLine($"    public {owner}(global::Orbit.Bindings.{target} target) : base(target, {literal}) {{ }}");
            code.AppendLine($"    static {owner} {View(target)}.Wrap(global::Orbit.Bindings.{target} target) => new(target);");
        }
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var member in type.GetMembers())
        {
            var attributes = member.GetAttributes();
            var binding = attributes.FirstOrDefault(a => a.AttributeClass?.ToDisplayString() == MemberAttribute);
            if (binding == null) continue;
            string native = binding.ConstructorArguments is [{ Value: string alias }] ? alias : member.Name;
            if (string.IsNullOrWhiteSpace(native) || native.Length >= 1024 || native.Any(char.IsControl) ||
                native.Equals("None", StringComparison.OrdinalIgnoreCase) || !names.Add(native))
            {
                Error(context, member, "Use a unique, non-empty UE member name shorter than 1024 characters.");
                continue;
            }
            if (member.IsStatic || member.IsVirtual || member.IsAbstract || member.IsOverride ||
                member.DeclaredAccessibility != Accessibility.Public || attributes.Any(a =>
                    IsFunctionAttribute(a) || a.AttributeClass?.ToDisplayString() is "Orbit.Contracts.UPropertyAttribute"
                        or "Orbit.Contracts.OrbitPropertyAttribute" or DefaultComponent or BindWidget))
            {
                Error(context, member, "Use [BlueprintMember] alone on a public non-virtual instance member.");
                continue;
            }
            string name = SymbolDisplay.FormatLiteral(native, true);
            if (member is IPropertySymbol property)
                EmitProxyProperty(context, code, property, name);
            else if (member is IMethodSymbol method)
                EmitProxyFunction(context, code, method, name);
        }
        code.AppendLine("}");
        context.AddSource($"{type}.Proxy.g.cs", code.ToString());
    }

    private static void EmitProxyProperty(SourceProductionContext context, StringBuilder code, IPropertySymbol property,
        string name)
    {
        int kind = ProxyKind(property.Type);
        if (kind is <= 0 or 36 || !property.IsPartialDefinition || property.IsIndexer || property.ReturnsByRef ||
            property.ReturnsByRefReadonly || property.GetMethod?.DeclaredAccessibility != Accessibility.Public ||
            property.SetMethod is not (null or { DeclaredAccessibility: Accessibility.Public, IsInitOnly: false }))
        {
            Error(context, property, "Expected a supported public partial Blueprint property with a getter and optional setter.");
            return;
        }
        string constraints = Interop.FrameCodec.Constraints([ProxyCodec(property.Type)!]);
        code.AppendLine($"    public partial {TypeName(property.Type)} {Escape(property.Name)}");
        code.AppendLine("    {");
        code.AppendLine("        get");
        code.AppendLine("        {");
        code.AppendLine($"            using var __orbitFrame = base.OpenMember(1, {name}, [{kind}]{constraints});");
        code.AppendLine("            __orbitFrame.Invoke();");
        code.AppendLine($"            return {Read(property.Type, 0, true)};");
        code.AppendLine("        }");
        if (property.SetMethod != null)
        {
            code.AppendLine("        set");
            code.AppendLine("        {");
            code.AppendLine($"            using var __orbitFrame = base.OpenMember(2, {name}, [{kind}]{constraints});");
            code.Append("    ");
            Write(code, property.Type, 0, "value", true);
            code.AppendLine("            __orbitFrame.Invoke();");
            code.AppendLine("        }");
        }
        code.AppendLine("    }");
    }

    private static void EmitProxyFunction(SourceProductionContext context, StringBuilder code, IMethodSymbol method,
        string name)
    {
        int result = ProxyKind(method.ReturnType);
        if (result < 0 || !method.IsPartialDefinition || method.MethodKind != MethodKind.Ordinary ||
            method.IsGenericMethod || method.ReturnsByRef || method.ReturnsByRefReadonly || method.Parameters.Length > 16 ||
            method.Parameters.Any(p => p.RefKind is not (RefKind.None or RefKind.Ref or RefKind.Out) ||
                p.IsParams || p.HasExplicitDefaultValue || p.Name.StartsWith("__orbit", StringComparison.Ordinal) ||
                ProxyKind(p.Type) <= 0))
        {
            Error(context, method, "Expected a supported public partial Blueprint function with up to 16 value/ref/out parameters.");
            return;
        }
        var kinds = method.Parameters.Select(p => ProxyKind(p.Type) |
            (p.RefKind == RefKind.Ref ? 0x40 : p.RefKind == RefKind.Out ? 0x80 : 0)).Append(result);
        string constraints = Interop.FrameCodec.Constraints(method.Parameters.Select(p => ProxyCodec(p.Type)!)
            .Append(ProxyCodec(method.ReturnType)!));
        code.Append("    ");
        EmitEvent(code, method, Escape(method.Name), $"base.OpenMember(3, {name}, [{string.Join(", ", kinds)}]{constraints})");
    }
}
