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
        return type is "FString" or "FText" or "TArray<int32>" or "TMap<int32,int32>" or "TSet<int32>" ||
            type.StartsWith("TSoftObjectPtr<", StringComparison.Ordinal) || type.StartsWith("TSoftClassPtr<", StringComparison.Ordinal) ||
            ScriptSurface.IsNativeStructArray(parameter.ParameterType) || ScriptSurface.StructElement(parameter.ParameterType) != null ||
            ScriptSurface.UsesContainer(parameter.ParameterType)
            ? $"const {type}&" : type;
    }

    private static string Arguments(ParameterInfo[] parameters, bool reflected)
    {
        return string.Join(", ", parameters.Select(p => $"{ParameterType(p, reflected)} {ScriptSurface.ParameterName(p)}"));
    }

    internal static void EmitInterface(StringBuilder code, Type type, ScriptSurface surface)
    {
        string? parent = surface.InterfaceParent?.Name;
        code.AppendLine();
        code.AppendLine($"// {type.FullName} {surface.Schema:X16}");
        code.AppendLine("UINTERFACE(BlueprintType, Blueprintable)");
        code.AppendLine($"class ORBITBRIDGE_API U{type.Name[1..]} : public {(parent == null ? "UInterface" : "U" + parent[1..])}");
        code.AppendLine("{");
        code.AppendLine("    GENERATED_BODY()");
        code.AppendLine("};");
        code.AppendLine();
        code.AppendLine($"class ORBITBRIDGE_API {type.Name}" + (parent == null ? "" : $" : public {parent}"));
        code.AppendLine("{");
        code.AppendLine("    GENERATED_BODY()");
        code.AppendLine("  public:");
        foreach (var method in surface.Functions)
        {
            code.AppendLine($"    UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = \"Orbit|{type.Name}\")");
            code.AppendLine($"    {ScriptSurface.NativeType(method.ReturnType)} {method.Name}({Arguments(method.GetParameters(), true)});");
        }
        code.AppendLine("};");
    }

    internal static void EmitEngineOverrides(StringBuilder code, string owner, ScriptSurface surface)
    {
        var events = new StringBuilder();
        for (int i = surface.InheritedFunctionCount; i < surface.Functions.Count; i++)
        {
            var method = surface.Functions[i];
            if (ScriptSurface.Hook(method) is not { } hook) continue;
            if (hook.Kind == "Montage")
            {
                code.AppendLine("    UFUNCTION()");
                code.AppendLine("    void OrbitMontageEnded(UAnimMontage* OrbitMontage, bool bOrbitInterrupted)");
                code.AppendLine("    {");
                code.AppendLine("        FOrbitCallFrame OrbitFrame;");
                code.AppendLine("        if (OrbitFrame.Put(0, static_cast<UObject*>(OrbitMontage)) && OrbitFrame.Put(1, bOrbitInterrupted))");
                code.AppendLine($"            CallScriptFrame({i}, OrbitFrame);");
                code.AppendLine("    }");
                continue;
            }
            if (hook.Kind is "Event" or "Notify")
            {
                events.AppendLine($"            if (OrbitEvent->GetFName() == TEXT(\"{hook.Name}\"))");
                events.AppendLine("            {");
                if (hook.Kind == "Notify")
                    events.AppendLine("                if (FOrbitCallFrame::DispatchAnimNotify(OrbitEvent, OrbitData,");
                else
                {
                    events.AppendLine($"                static constexpr uint8 OrbitPins[] = {{ {string.Join(", ", hook.Signature)} }};");
                    events.AppendLine("                if (FOrbitCallFrame::DispatchNativeEvent(OrbitEvent, OrbitData, OrbitPins,");
                }
                if (hook.Kind == "Notify" && method.DeclaringType!.IsAssignableTo(typeof(Orbit.Bindings.UAnimNotifyState)))
                    events.AppendLine($"                    [this](FOrbitCallFrame& Frame) {{ TGuardValue<UWorld*> Scope(OrbitNotifyWorld, Frame.NotifyWorld); return CallScriptFrame({i}, Frame); }})) return;");
                else
                    events.AppendLine($"                    [this](FOrbitCallFrame& Frame) {{ return CallScriptFrame({i}, Frame); }})) return;");
                events.AppendLine("            }");
                continue;
            }
            var parameters = method.GetParameters();
            string function = hook.Kind == "NativeEvent" ? hook.Name + "_Implementation" : hook.Name;
            string result = ScriptSurface.NativeType(method.ReturnType);
            string args = string.Join(", ", parameters.Select((p, j) =>
            {
                string type = ScriptSurface.NativeType(p.ParameterType);
                return ((hook.References & (1 << j)) != 0 ? $"const {type}&" : type) + $" OrbitArg{j}";
            }));
            string forwarded = string.Join(", ", parameters.Select((_, j) => $"OrbitArg{j}"));
            string fallback = $"return Super::{function}({forwarded});";
            string self = hook.Constant ? $"const_cast<{owner}*>(this)" : "this";
            code.AppendLine($"    virtual {result} {function}({args}){(hook.Constant ? " const" : "")} override");
            code.AppendLine("    {");
            code.AppendLine($"        if (!IsInGameThread() || IsTemplate()) {fallback}");
            code.AppendLine("        FOrbitCallFrame OrbitFrame;");
            for (int j = 0; j < parameters.Length; j++)
                code.AppendLine($"        if (!OrbitFrame.Put({j}, OrbitArg{j})) {fallback}");
            // A script can throw after invoking Super. Remember its result and never replay native side effects.
            string parentArgs = string.Join(", ", parameters.Select((_, j) => $"OrbitParentArg{j}"));
            code.AppendLine($"        static constexpr uint8 OrbitParentPins[] = {{ {string.Join(", ", hook.Signature)} }};");
            code.AppendLine(result == "void" ? "        bool bOrbitParentDone = false;" : $"        TOptional<{result}> OrbitParentResult;");
            string capture = result == "void" ? "bOrbitParentDone" : "OrbitParentResult";
            code.AppendLine($"        auto OrbitParentInvoke = [this, &{capture}](FOrbitCallFrame& OrbitArgs) -> bool");
            code.AppendLine("        {");
            for (int j = 0; j < parameters.Length; j++)
            {
                code.AppendLine($"            {ScriptSurface.NativeType(parameters[j].ParameterType)} OrbitParentArg{j}{{}};");
                code.AppendLine($"            if (!OrbitArgs.Get({j}, OrbitParentArg{j})) return false;");
            }
            if (result == "void")
            {
                code.AppendLine($"            Super::{function}({parentArgs});");
                code.AppendLine("            bOrbitParentDone = true;");
                code.AppendLine("            return true;");
            }
            else
            {
                code.AppendLine($"            OrbitParentResult.Emplace(Super::{function}({parentArgs}));");
                code.AppendLine("            return OrbitArgs.Put(16, OrbitParentResult.GetValue());");
            }
            code.AppendLine("        };");
            code.AppendLine($"        FOrbitNativeParent OrbitParentScope(this, TEXT(\"{hook.Name}\"), OrbitParentPins, OrbitParentInvoke);");
            if (result == "void")
                code.AppendLine($"        if ({self}->CallScriptFrame({i}, OrbitFrame) != 0 && !bOrbitParentDone) {fallback}");
            else
            {
                code.AppendLine($"        {result} OrbitResult{{}};");
                code.AppendLine($"        if ({self}->CallScriptFrame({i}, OrbitFrame) == 0 && OrbitFrame.Get(16, OrbitResult)) return OrbitResult;");
                code.AppendLine("        if (OrbitParentResult.IsSet()) return OrbitParentResult.GetValue();");
                code.AppendLine($"        {fallback}");
            }
            code.AppendLine("    }");
        }
        if (events.Length == 0) return;
        code.AppendLine("    virtual void ProcessEvent(UFunction* OrbitEvent, void* OrbitData) override");
        code.AppendLine("    {");
        code.AppendLine("        if (OrbitEvent && IsInGameThread() && !IsTemplate())");
        code.AppendLine("        {");
        code.Append(events);
        code.AppendLine("        }");
        code.AppendLine("        Super::ProcessEvent(OrbitEvent, OrbitData);");
        code.AppendLine("    }");
    }

    internal static void EmitFunction(StringBuilder code, string owner, MethodInfo method, int slot, FunctionKind kind,
        bool repNotify, MethodInfo? contract)
    {
        var parameters = method.GetParameters();
        string result = ScriptSurface.NativeType(method.ReturnType);
        code.AppendLine();
        if (contract != null)
        {
            // UHT owns the reflected declaration on the interface. Only supply its native override.
            code.AppendLine($"    virtual {result} {method.Name}_Implementation({Arguments(parameters, false)}) override");
        }
        else
        {
            string specifier = kind == FunctionKind.Callable ? "" : $"{kind}, ";
            if (ScriptSurface.IsRpc(kind))
                specifier += ScriptSurface.IsReliable(method) ? "Reliable, " : "Unreliable, ";
            code.AppendLine($"    UFUNCTION(BlueprintCallable, {specifier}Category = \"Orbit|{owner}\")");
            string declaration = $"    {result} {method.Name}({Arguments(parameters, true)})";
            if (kind != FunctionKind.Callable)
            {
                code.AppendLine(declaration + ";");
                if (kind == FunctionKind.BlueprintImplementableEvent)
                    return;
                declaration = $"    virtual {result} {method.Name}_Implementation({Arguments(parameters, false)})";
            }
            code.AppendLine(declaration);
        }
        code.AppendLine("    {");
        if (repNotify)
        {
            EmitRepNotify(code, method, slot, parameters);
        }
        else if (ScriptSurface.UsesFrame(method))
        {
            EmitManagedCall(code, method, parameters, result, slot, contract);
        }
        else
        {
            string prefix = result == "void" ? "" : "return ";
            string value = parameters.Length == 0 ? "0" : ScriptSurface.ParameterName(parameters[0]);
            code.AppendLine($"        {prefix}CallScriptFunction({slot}, {value});");
        }
        code.AppendLine("    }");
        if (ScriptSurface.ExposesCallStatus(method))
        {
            // Reuse the original slot, including its scalar fast path and atomic frame conversions.
            string pins = parameters.Length == 0 ? "" : Arguments(parameters, true) + ", ";
            string values = string.Join(", ", parameters.Select(ScriptSurface.ParameterName));
            string assign = result == "void" ? "" : "orbitCheckedResult = ";
            code.AppendLine();
            code.AppendLine($"    UFUNCTION(BlueprintCallable, Category = \"Orbit|{owner}\")");
            code.AppendLine($"    {result} {method.Name}WithStatus({pins}bool& bCallSucceeded)");
            code.AppendLine("    {");
            if (result != "void")
                code.AppendLine($"        {result} orbitCheckedResult = {DefaultValue(result)};");
            code.AppendLine($"        bCallSucceeded = FOrbitCallFrame::TryInvoke([&] {{ {assign}this->{method.Name}({values}); }});");
            if (result != "void")
                code.AppendLine("        return orbitCheckedResult;");
            code.AppendLine("    }");
        }
    }

    private static void EmitRepNotify(StringBuilder code, MethodInfo method, int slot, ParameterInfo[] parameters)
    {
        if (parameters.Length == 0)
        {
            code.AppendLine($"        NotifyScriptReplication({slot});");
            return;
        }

        // The initial bunch can arrive before the managed instance is bound. Copy
        // values out of UE's call stack and revalidate object pointers on dispatch.
        var previous = parameters[0];
        string value = ScriptSurface.ParameterName(previous);
        string type = ScriptSurface.NativeType(previous.ParameterType);
        bool pointer = type.EndsWith('*');
        string capture = pointer ? $"TWeakObjectPtr<{type[..^1]}>({value})" : value;
        code.AppendLine($"        this->NotifyScriptReplication({slot}, [this, orbitPrevious = {capture}]()");
        code.AppendLine("        {");
        if (previous.ParameterType == typeof(int))
            code.AppendLine($"            this->CallScriptFunction({slot}, orbitPrevious);");
        else
        {
            code.AppendLine("            FOrbitCallFrame orbitFrame;");
            code.AppendLine($"            if (orbitFrame.Put(0, orbitPrevious{(pointer ? ".Get()" : "")}))");
            code.AppendLine($"                this->CallScriptFrame({slot}, orbitFrame);");
            code.AppendLine($"            else FOrbitCallFrame::Reject(this, TEXT(\"{method.Name}\"), TEXT(\"previous value conversion\"));");
        }
        code.AppendLine("        });");
    }

    private static string DefaultValue(string type)
    {
        return ScriptSurface.NativeDefault(type) ?? "{}";
    }

    internal static bool UsesContainers(MethodInfo method)
    {
        return ScriptSurface.UsesContainer(method.ReturnType) ||
            method.GetParameters().Any(parameter => ScriptSurface.UsesContainer(parameter.ParameterType));
    }

    private static void EmitContainerLookup(StringBuilder code, MethodInfo method, string indent, string fail,
        Type? contract = null)
    {
        if (UsesContainers(method))
        {
            // A derived Blueprint may have overridden this function with a different UFunction owner.
            string owner = contract == null ? "" : $"U{contract.Name[1..]}::";
            code.AppendLine($"{indent}UFunction* const orbitFunction = {owner}StaticClass()->FindFunctionByName(TEXT(\"{method.Name}\"), EIncludeSuperFlag::ExcludeSuper);");
            code.AppendLine($"{indent}if (!orbitFunction) {fail}");
        }
    }

    private static string Transfer(string operation, ParameterInfo parameter, string value)
    {
        int index = parameter.Position < 0 ? ReturnSlot : parameter.Position;
        if (!ScriptSurface.UsesContainer(parameter.ParameterType))
        {
            return $"{operation}({index}, {value})";
        }
        string field = index == ReturnSlot ? "orbitFunction->GetReturnProperty()" :
            $"FindFProperty<FProperty>(orbitFunction, TEXT(\"{ScriptSurface.ParameterName(parameter)}\"))";
        return $"{operation}Container({index}, {field}, &{value})";
    }

    private static void EmitManagedCall(StringBuilder code, MethodInfo method, ParameterInfo[] parameters, string result, int slot,
        MethodInfo? contract)
    {
        string fail = result == "void" ? "return;" : $"return {DefaultValue(result)};";
        string Reject(string stage) =>
            $"{{ FOrbitCallFrame::Reject(this, TEXT(\"{method.Name}\"), TEXT(\"{stage}\")); {fail} }}";
        EmitContainerLookup(code, method, "        ", Reject("function lookup"), contract?.DeclaringType);
        // A C# implementation may give its parameters different names than the interface declaration.
        var reflected = contract?.GetParameters() ?? parameters;
        code.AppendLine("        FOrbitCallFrame orbitFrame;");
        foreach (var p in parameters.Where(p => !p.IsOut))
        {
            string input = ScriptSurface.ParameterName(p);
            code.AppendLine($"        if (!orbitFrame.{Transfer("Put", reflected[p.Position], input)}) {Reject("input " + input)}");
        }
        code.AppendLine($"        if (CallScriptFrame({slot}, orbitFrame) != 0) {fail}");
        // Publish ref/out only after every conversion, including the return value, succeeds.
        var outputs = parameters.Where(p => p.ParameterType.IsByRef).ToArray();
        foreach (var p in outputs)
        {
            string type = ScriptSurface.NativeType(p.ParameterType);
            code.AppendLine($"        {type} orbitOut{p.Position} = {DefaultValue(type)};");
            code.AppendLine($"        if (!orbitFrame.{Transfer("Get", reflected[p.Position], $"orbitOut{p.Position}")}) {Reject("output " + ScriptSurface.ParameterName(p))}");
        }
        if (result != "void")
        {
            code.AppendLine($"        {result} orbitResult = {DefaultValue(result)};");
            code.AppendLine($"        if (!orbitFrame.{Transfer("Get", method.ReturnParameter, "orbitResult")}) {Reject("return value conversion")}");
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

    internal static void EmitFrameEvents(StringBuilder code, ScriptSurface surface, string slot, string frame)
    {
        var events = surface.EventSlots.Values.Where(i => i >= surface.InheritedFunctionCount &&
            ScriptSurface.UsesFrame(surface.Functions[i])).ToArray();
        if (events.Length == 0)
        {
            return;
        }
        code.AppendLine();
        code.AppendLine($"    virtual int32 InvokeScriptFrame(int32 {slot}, FOrbitCallFrame& {frame}) override");
        code.AppendLine("    {");
        code.AppendLine($"        switch ({slot})");
        code.AppendLine("        {");
        foreach (int index in events)
        {
            var method = surface.Functions[index];
            var parameters = method.GetParameters();
            code.AppendLine($"        case {index}:");
            code.AppendLine("        {");
            EmitContainerLookup(code, method, "            ", "return -2;");
            foreach (var p in parameters)
            {
                string type = ScriptSurface.NativeType(p.ParameterType);
                code.AppendLine($"            {type} orbitArg{p.Position} = {DefaultValue(type)};");
                if (!p.IsOut)
                {
                    code.AppendLine($"            if (!{frame}.{Transfer("Get", p, $"orbitArg{p.Position}")}) return -2;");
                }
            }
            bool returns = method.ReturnType != typeof(void);
            string prefix = returns ? "const auto orbitResult = " : "";
            string suffix = ScriptSurface.KindOf(method) == FunctionKind.Delegate ? ".Broadcast" : "";
            string arguments = string.Join(", ", parameters.Select(p => $"orbitArg{p.Position}"));
            code.AppendLine($"            {prefix}this->{method.Name}{suffix}({arguments});");
            foreach (var p in parameters.Where(p => p.ParameterType.IsByRef))
            {
                code.AppendLine($"            if (!{frame}.{Transfer("Put", p, $"orbitArg{p.Position}")}) return -2;");
            }
            if (returns)
            {
                code.AppendLine($"            if (!{frame}.{Transfer("Put", method.ReturnParameter, "orbitResult")}) return -2;");
            }
            code.AppendLine("            return 0;");
            code.AppendLine("        }");
        }
        Program.EmitFallback(code, surface, $"InvokeScriptFrame({slot}, {frame})");
        code.AppendLine("        }");
        code.AppendLine("    }");
    }
}
