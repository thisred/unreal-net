using System.Text;

namespace Orbit.Generator;

internal static class NativeEmitter
{
    internal static string Generate(Surface model, WorldBinding[] world, string schema)
    {
        var code = new StringBuilder();
        code.AppendLine($"constexpr uint64 OrbitSchema = 0x{schema}ULL;");
        EmitComponents(code, model.Components);
        foreach (var method in model.Methods)
        {
            EmitFunction(code, method);
        }
        ActorEmitter.EmitNative(code, world);
        code.AppendLine("static const FOrbitFunction Functions[] = {");
        foreach (var method in model.Methods)
        {
            code.AppendLine($"    reinterpret_cast<FOrbitFunction>(&{method.Owner}_{method.Name}),");
        }
        foreach (string name in ActorEmitter.Adapters.Concat(world.Select(b => $"{b.Method.Owner}_{b.Method.Name}")))
        {
            code.AppendLine($"    reinterpret_cast<FOrbitFunction>(&{name}),");
        }
        code.AppendLine("};");
        if (model.Widgets.Length == 0)
        {
            code.AppendLine("""
                static bool RegisterWidgets(UWidgetTree*, FString& Error)
                {
                    Error = TEXT("This game was generated without a UMG panel.");
                    return false;
                }
                static void Wire(UButton*, int32, bool) {}
                """);
            return code.ToString();
        }
        code.AppendLine("static bool RegisterWidgets(UWidgetTree* Tree, FString& Error)\n{");
        for (int i = 0; i < model.Widgets.Length; i++)
        {
            var widget = model.Widgets[i];
            code.AppendLine($"    if (!Register<{widget.Type}>(Tree, TEXT(\"{widget.Name}\"), {i}, Error)) return false;");
        }
        code.AppendLine("    return true;\n}");
        code.AppendLine("static void Wire(UButton* Button, int32 Slot, bool Enable)\n{");
        for (int i = 0; i < model.Events.Length; i++)
        {
            code.AppendLine($"    SetRoute(Button, Button->{model.Events[i].Name}, Slot, {i}, Enable);");
        }
        code.AppendLine("}");
        return code.ToString();
    }

    internal static string GenerateProbeTable(Surface model, string schema)
    {
        var code = new StringBuilder();
        int clicked = Array.IndexOf(model.Events, new Signal("UButton", "OnClicked"));
        code.AppendLine($"constexpr uint64_t OrbitSchema = 0x{schema}ULL;");
        code.AppendLine($"constexpr int32_t OrbitClick = {2 + clicked};");
        code.AppendLine("static NSString* const WidgetNames[] = {");
        foreach (var widget in model.Widgets)
        {
            code.AppendLine($"    @\"{widget.Name}\",");
        }
        code.AppendLine("};");
        code.AppendLine("static const uintptr_t Functions[] = {");
        foreach (var method in model.Methods)
        {
            code.AppendLine($"    reinterpret_cast<uintptr_t>(&{method.Owner}_{method.Name}),");
        }
        code.AppendLine("};");
        return code.ToString();
    }

    private static void EmitComponents(StringBuilder code, ComponentDefinition[] components)
    {
        code.AppendLine("static UClass* ResolveComponentClass(uint16 Kind)\n{");
        code.AppendLine("    switch (Kind)\n    {");
        for (int i = 0; i < components.Length; i++)
        {
            code.AppendLine($"    case {i + 1}: return {components[i].Name}::StaticClass();");
        }
        code.AppendLine("    default: return nullptr;\n    }\n}");
        code.AppendLine("static int32 CDECL AddComponent(uint64 Key, uint16 Kind, uint64* Out)\n{");
        code.AppendLine("    return AddRuntimeComponent(Key, ResolveComponentClass(Kind), Out);\n}");
        code.AppendLine("static int32 CDECL ComponentKind(uint64 Key, uint16* Out)\n{");
        code.AppendLine("    UActorComponent* Component = ResolveActorComponent(Key);");
        code.AppendLine("    if (!Component) return -1;");
        code.AppendLine("    if (!Out) return -2;");
        // Descendants must win over their bases. Unlisted classes inherit the closest known proxy.
        for (int i = components.Length - 1; i > 0; i--)
        {
            string branch = i == components.Length - 1 ? "if" : "else if";
            code.AppendLine($"    {branch} (Component->IsA<{components[i].Name}>()) *Out = {i + 1};");
        }
        code.AppendLine("    else *Out = 1;\n    return 0;\n}");
    }

    private static void EmitFunction(StringBuilder code, Method method)
    {
        var (owner, name, result, args) = method;
        var (parameters, expression) = (result, args) switch
        {
            ("void", ["float"]) => ("float Value", $"Target->{name}(Value);"),
            ("void", ["bool"]) => ("uint8 Value", $"Target->{name}(Value != 0);"),
            ("void", ["FLinearColor"]) => ("uint32 Rgb", $"Target->{name}(FromRgb(Rgb));"),
            ("void", ["FSlateColor"]) => ("uint32 Rgb", $"Target->{name}(FSlateColor(FromRgb(Rgb)));"),
            ("void", ["FText"]) => ("const TCHAR* Text, int32 Length",
                $"Target->{name}(FText::FromString(FString(Length, Text)));"),
            ("float", []) => ("float* Out", $"*Out = Target->{name}();"),
            ("bool", []) => ("uint8* Out", $"*Out = Target->{name}() ? 1 : 0;"),
            ("FText", []) => ("TCHAR* Out, int32 Capacity", $"return CopyText(Target->{name}(), Out, Capacity);"),
            _ => throw new InvalidDataException($"No converter for {result} {owner}.{name}({string.Join(", ", args)}).")
        };
        code.AppendLine($"static int32 CDECL {owner}_{name}(uint64 Key, {parameters})\n{{");
        code.AppendLine($"    {owner}* Target = Resolve<{owner}>(Key);");
        code.AppendLine("    if (!Target) return -1;");
        code.AppendLine($"    {expression}");
        if (result != "FText")
        {
            code.AppendLine("    return 0;");
        }
        code.AppendLine("}");
    }
}
