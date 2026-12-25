using System.Text;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;

namespace Orbit.BehaviorGenerator;

public sealed partial class BehaviorGenerator
{
    private static string TypeName(ITypeSymbol type)
    {
        return type.ToDisplayString(SymbolDisplayFormat.FullyQualifiedFormat
            .WithMiscellaneousOptions(SymbolDisplayMiscellaneousOptions.IncludeNullableReferenceTypeModifier |
                SymbolDisplayMiscellaneousOptions.EscapeKeywordIdentifiers | SymbolDisplayMiscellaneousOptions.UseSpecialTypes));
    }

    private static bool UsesFrame(IMethodSymbol method)
    {
        return method.OverriddenMethod?.GetAttributes().Any(a =>
                a.AttributeClass?.ToDisplayString() == "Orbit.Bindings.NativeHookAttribute") == true ||
            method.ReturnType.SpecialType is not (SpecialType.System_Int32 or SpecialType.System_Void) ||
            method.Parameters.Length > 1 ||
            method.Parameters.Any(p => p.RefKind != RefKind.None || p.Type.SpecialType != SpecialType.System_Int32);
    }

    private static bool TryEmitFunction(IMethodSymbol method, AttributeData attribute, SourceProductionContext context, out string source)
    {
        source = "";
        bool multicast = attribute.AttributeClass?.ToDisplayString() == "Orbit.Contracts.UDelegateAttribute";
        bool native = Flag(attribute, "BlueprintNativeEvent");
        bool blueprint = Flag(attribute, "BlueprintImplementableEvent");
        bool rpc = IsRpc(attribute);
        if (rpc || Flag(attribute, "Reliable"))
        {
            int modes = attribute.NamedArguments.Count(pair =>
                pair.Key is "Server" or "Client" or "NetMulticast" && pair.Value.Value is true);
            if (modes != 1 || native || blueprint || multicast || ManagedRoot(method.ContainingType) is null or "UObject" ||
                !method.IsPartialDefinition || !method.ReturnsVoid || method.Parameters.Any(p => p.RefKind != RefKind.None))
            {
                Error(context, method, "Declare a public partial void RPC on a [UClass] Actor or component. Use exactly one of Server, Client or NetMulticast, with value parameters and no Blueprint events or delegates.");
                return false;
            }
            native = true;
        }
        bool entry = native || blueprint || multicast;
        if (multicast && method.Parameters.Any(p => Accessor(p.Type) == "IntMap" || ContainerAccessor(p.Type) != null))
        {
            Error(context, method, "Wrap typed containers in a [UStruct] for Blueprint delegates.");
            return false;
        }
        if (native && blueprint || multicast && (native || blueprint || !method.ReturnsVoid) ||
            entry != method.IsPartialDefinition || method.RefKind != RefKind.None || method.IsGenericMethod ||
            !method.ContainingType.DeclaringSyntaxReferences.Any(r => r.GetSyntax() is ClassDeclarationSyntax c && c.Modifiers.Any(SyntaxKind.PartialKeyword)))
        {
            Error(context, method, "Use a partial class, an ordinary [UFunction] method or a single partial Blueprint event or void delegate.");
            return false;
        }
        if ((!method.ReturnsVoid && Accessor(method.ReturnType) == null) ||
            method.Parameters.Length > (multicast ? 8 : 16) ||
            method.Parameters.Any(p => p.RefKind is not (RefKind.None or RefKind.Ref or RefKind.Out) ||
                multicast && p.RefKind != RefKind.None || p.IsParams || p.HasExplicitDefaultValue ||
                Accessor(p.Type) == null || p.Name.StartsWith("__orbit", StringComparison.Ordinal)))
        {
            Error(context, method, "Unsupported UE signature. Use up to 16 value/ref/out parameters, or up to eight value parameters for a delegate.");
            return false;
        }

        string name = Escape(method.Name);
        if (!UsesFrame(method))
        {
            string argument = method.Parameters.Length == 0 ? "0" : Escape(method.Parameters[0].Name);
            string parameter = method.Parameters.Length == 0 ? "" : "int " + argument;
            string result = method.ReturnsVoid ? "" : "return ";
            source = $$"""
                public partial {{TypeName(method.ReturnType)}} {{name}}({{parameter}})
                    {
                        {{result}}this.InvokeBlueprint(nameof({{name}}), {{argument}});
                    }
                """;
            return true;
        }

        var code = new StringBuilder();
        if (entry)
        {
            EmitEvent(code, method, name);
        }
        if (!entry || native)
        {
            if (entry)
            {
                code.AppendLine("    [global::Orbit.Contracts.GeneratedBinding]");
            }
            EmitCallback(code, method, native);
        }
        source = code.ToString();
        return true;
    }

    private static string Modifier(IParameterSymbol parameter)
    {
        return parameter.RefKind switch
        {
            RefKind.Ref => "ref ",
            RefKind.Out => "out ",
            _ => ""
        };
    }

    private static string Read(ITypeSymbol type, int slot, bool proxy = false)
    {
        string accessor = proxy ? ProxyCodec(type)!.Accessor : Accessor(type)!;
        string cast = ReadCast(type, accessor);
        return $"{cast}__orbitFrame[{slot}].Read{accessor}()";
    }

    private static void Write(StringBuilder code, ITypeSymbol type, int slot, string expression, bool proxy = false)
    {
        string accessor = proxy ? ProxyCodec(type)!.Accessor : Accessor(type)!;
        string cast = accessor == "EnumByte" ? "(byte)" : "";
        code.AppendLine($"        __orbitFrame[{slot}].Write{accessor}({cast}{expression});");
    }

    private static void EmitEvent(StringBuilder code, IMethodSymbol method, string name, string? proxy = null)
    {
        string parameters = string.Join(", ", method.Parameters.Select(p => Modifier(p) + TypeName(p.Type) + " " + Escape(p.Name)));
        code.AppendLine($"public partial {TypeName(method.ReturnType)} {name}({parameters})");
        code.AppendLine("    {");
        code.AppendLine(proxy == null
            ? $"        using var __orbitFrame = this.OpenBlueprintCall(nameof(this.{name}));"
            : $"        using var __orbitFrame = {proxy};");
        foreach (var p in method.Parameters.Where(p => p.RefKind != RefKind.Out))
        {
            Write(code, p.Type, p.Ordinal, Escape(p.Name), proxy != null);
        }
        code.AppendLine("        __orbitFrame.Invoke();");
        if (!method.ReturnsVoid)
        {
            code.AppendLine($"        var __orbitResult = {Read(method.ReturnType, 16, proxy != null)};");
        }
        // Complete all conversions before writing any caller-owned ref or out parameter.
        foreach (var p in method.Parameters.Where(p => p.RefKind != RefKind.None))
        {
            code.AppendLine($"        var __orbitOut{p.Ordinal} = {Read(p.Type, p.Ordinal, proxy != null)};");
        }
        foreach (var p in method.Parameters.Where(p => p.RefKind != RefKind.None))
        {
            code.AppendLine($"        {Escape(p.Name)} = __orbitOut{p.Ordinal};");
        }
        if (!method.ReturnsVoid)
        {
            code.AppendLine("        return __orbitResult;");
        }
        code.AppendLine("    }");
    }

    private static void EmitCallback(StringBuilder code, IMethodSymbol method, bool native)
    {
        code.AppendLine($"    private void __OrbitCall_{method.Name}(global::Orbit.Bindings.ScriptCall __orbitFrame)");
        code.AppendLine("    {");
        foreach (var p in method.Parameters)
        {
            string init = p.RefKind == RefKind.Out ? "" : " = " + Read(p.Type, p.Ordinal);
            code.AppendLine($"        {TypeName(p.Type)} arg{p.Ordinal}{init};");
        }
        string target = native ? method.Name + "_Implementation" : Escape(method.Name);
        string args = string.Join(", ", method.Parameters.Select(p => Modifier(p) + "arg" + p.Ordinal));
        string result = method.ReturnsVoid ? "" : "var __orbitResult = ";
        code.AppendLine($"        {result}this.{target}({args});");
        foreach (var p in method.Parameters.Where(p => p.RefKind != RefKind.None))
        {
            Write(code, p.Type, p.Ordinal, "arg" + p.Ordinal);
        }
        if (!method.ReturnsVoid)
        {
            Write(code, method.ReturnType, 16, "__orbitResult");
        }
        code.AppendLine("    }");
    }
}
