using System.Reflection;
using System.Text;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static class FunctionEmitter
{
    private static readonly string[] DelegateSuffix =
    [
        "", "_OneParam", "_TwoParams", "_ThreeParams", "_FourParams",
        "_FiveParams", "_SixParams", "_SevenParams", "_EightParams"
    ];

    private const int ReturnSlot = 16;

    internal static void EmitDelegate(StringBuilder code, MethodInfo method, string signature)
    {
        var parameters = method.GetParameters();
        code.Append($"DECLARE_DYNAMIC_MULTICAST_DELEGATE{DelegateSuffix[parameters.Length]}({signature}");
        foreach (var p in parameters)
        {
            code.Append($", {ParameterType(p, false)}, {ScriptSurface.ParameterName(p)}");
        }
        code.AppendLine(");");
    }

    private static string ParameterType(ParameterInfo parameter, bool reflected)
    {
        string type = ScriptSurface.NativeType(parameter.ParameterType);
        if (parameter.ParameterType.IsByRef)
        {
            return reflected && !parameter.IsOut ? $"UPARAM(ref) {type}&" : $"{type}&";
        }
        return type is "FString" or "TArray<int32>" or "TMap<int32,int32>" or "TSet<int32>" ||
            ScriptSurface.StructElement(parameter.ParameterType) != null
            ? $"const {type}&" : type;
    }

    private static string Arguments(ParameterInfo[] parameters, bool reflected)
    {
        return string.Join(", ", parameters.Select(p => $"{ParameterType(p, reflected)} {ScriptSurface.ParameterName(p)}"));
    }

    internal static void EmitFunction(StringBuilder code, string owner, MethodInfo method, int slot, FunctionKind kind)
    {
        var parameters = method.GetParameters();
        string result = ScriptSurface.NativeType(method.ReturnType);
        string specifier = kind == FunctionKind.Callable ? "" : $"{kind}, ";
        code.AppendLine();
        code.AppendLine($"    UFUNCTION(BlueprintCallable, {specifier}Category = \"Orbit|{owner}\")");
        string declaration = $"    {result} {method.Name}({Arguments(parameters, true)})";
        if (kind != FunctionKind.Callable)
        {
            code.AppendLine(declaration + ";");
            if (kind == FunctionKind.BlueprintImplementableEvent)
            {
                return;
            }
            declaration = $"    virtual {result} {method.Name}_Implementation({Arguments(parameters, false)})";
        }
        code.AppendLine(declaration);
        code.AppendLine("    {");
        if (ScriptSurface.UsesFrame(method))
        {
            EmitManagedCall(code, parameters, result, slot);
        }
        else
        {
            string prefix = result == "void" ? "" : "return ";
            string value = parameters.Length == 0 ? "0" : ScriptSurface.ParameterName(parameters[0]);
            code.AppendLine($"        {prefix}CallScriptFunction({slot}, {value});");
        }
        code.AppendLine("    }");
    }

    private static string DefaultValue(string type)
    {
        return type == "FVector" ? "FVector::ZeroVector" : "{}";
    }

    private static void EmitManagedCall(StringBuilder code, ParameterInfo[] parameters, string result, int slot)
    {
        string fail = result == "void" ? "return;" : $"return {DefaultValue(result)};";
        code.AppendLine("        FOrbitCallFrame orbitFrame;");
        foreach (var p in parameters.Where(p => !p.IsOut))
        {
            code.AppendLine($"        if (!orbitFrame.Put({p.Position}, {ScriptSurface.ParameterName(p)})) {fail}");
        }
        code.AppendLine($"        if (CallScriptFrame({slot}, orbitFrame) != 0) {fail}");
        // Publish ref/out only after every conversion, including the return value, succeeds.
        var outputs = parameters.Where(p => p.ParameterType.IsByRef).ToArray();
        foreach (var p in outputs)
        {
            string type = ScriptSurface.NativeType(p.ParameterType);
            code.AppendLine($"        {type} orbitOut{p.Position} = {DefaultValue(type)};");
            code.AppendLine($"        if (!orbitFrame.Get({p.Position}, orbitOut{p.Position})) {fail}");
        }
        if (result != "void")
        {
            code.AppendLine($"        {result} orbitResult = {DefaultValue(result)};");
            code.AppendLine($"        if (!orbitFrame.Get({ReturnSlot}, orbitResult)) {fail}");
        }
        foreach (var p in outputs)
        {
            code.AppendLine($"        {ScriptSurface.ParameterName(p)} = MoveTemp(orbitOut{p.Position});");
        }
        if (result != "void")
        {
            code.AppendLine("        return orbitResult;");
        }
    }

    internal static void EmitFrameEvents(StringBuilder code, ScriptSurface surface)
    {
        var events = surface.EventSlots.Values.Where(i => ScriptSurface.UsesFrame(surface.Functions[i])).ToArray();
        if (events.Length == 0)
        {
            return;
        }
        code.AppendLine();
        code.AppendLine("    virtual int32 InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame) override");
        code.AppendLine("    {");
        code.AppendLine("        switch (Slot)");
        code.AppendLine("        {");
        foreach (int index in events)
        {
            var method = surface.Functions[index];
            var parameters = method.GetParameters();
            code.AppendLine($"        case {index}:");
            code.AppendLine("        {");
            foreach (var p in parameters)
            {
                string type = ScriptSurface.NativeType(p.ParameterType);
                code.AppendLine($"            {type} orbitArg{p.Position} = {DefaultValue(type)};");
                if (!p.IsOut)
                {
                    code.AppendLine($"            if (!Frame.Get({p.Position}, orbitArg{p.Position})) return -2;");
                }
            }
            bool returns = method.ReturnType != typeof(void);
            string prefix = returns ? "const auto orbitResult = " : "";
            string suffix = ScriptSurface.KindOf(method) == FunctionKind.Delegate ? ".Broadcast" : "";
            string arguments = string.Join(", ", parameters.Select(p => $"orbitArg{p.Position}"));
            code.AppendLine($"            {prefix}this->{method.Name}{suffix}({arguments});");
            foreach (var p in parameters.Where(p => p.ParameterType.IsByRef))
            {
                code.AppendLine($"            if (!Frame.Put({p.Position}, orbitArg{p.Position})) return -2;");
            }
            if (returns)
            {
                code.AppendLine($"            if (!Frame.Put({ReturnSlot}, orbitResult)) return -2;");
            }
            code.AppendLine("            return 0;");
            code.AppendLine("        }");
        }
        code.AppendLine("        default: return -2;");
        code.AppendLine("        }");
        code.AppendLine("    }");
    }
}
