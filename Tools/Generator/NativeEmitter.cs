using System.Text;

namespace Orbit.Generator;

internal static class NativeEmitter
{
    internal static string Generate(Surface model, WorldBinding[] world, string schema)
    {
        var code = new StringBuilder();
        foreach (string header in model.Components.Select(c => c.Header).OfType<string>().Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal))
        {
            code.AppendLine($"#include \"{header}\"");
        }
        code.AppendLine("namespace OrbitNative\n{");
        code.AppendLine($"constexpr uint64 OrbitSchema = 0x{schema}ULL;");
        EmitComponents(code, model.Components);
        foreach (var method in model.Methods)
        {
            EmitFunction(code, method);
        }
        ActorEmitter.EmitNative(code, world, model.Components);
        code.AppendLine("static const FOrbitFunction Functions[] = {");
        foreach (var method in model.Methods)
        {
            code.AppendLine($"    reinterpret_cast<FOrbitFunction>(&{method.Owner}_{method.Name}),");
        }
        foreach (string name in ActorEmitter.Adapters.Concat(world.Select(b => $"{b.Method.Owner}_{b.Method.Name}"))
            .Concat(ActorEmitter.TrailingAdapters))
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
            return code.AppendLine("} // namespace OrbitNative").ToString();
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
        return code.AppendLine("} // namespace OrbitNative").ToString();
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
        bool reflected = components.Any(c => c.Module != null);
        if (reflected)
        {
            // Resolve on demand. An enabled module may not have loaded when the first
            // component was seen, and the bridge must never load a project DLL itself.
            code.AppendLine("static FTopLevelAssetPath ExternalComponentPath(uint16 Kind)\n{\n    switch (Kind)\n    {");
            for (int i = 0; i < components.Length; i++)
            {
                if (components[i].Module is { } module)
                    code.AppendLine($"    case {i + 1}: return FTopLevelAssetPath(TEXT(\"/Script/{module}\"), TEXT(\"{components[i].Name[1..]}\"));");
            }
            code.AppendLine("    default: return {};\n    }\n}");
        }
        code.AppendLine("static UClass* ResolveComponentClass(uint16 Kind)\n{");
        code.AppendLine("    switch (Kind)\n    {");
        for (int i = 0; i < components.Length; i++)
        {
            if (components[i].Module == null)
                code.AppendLine($"    case {i + 1}: return {components[i].Name}::StaticClass();");
        }
        if (reflected)
            code.AppendLine("""
                    default:
                        const FTopLevelAssetPath Path = ExternalComponentPath(Kind);
                        UClass* Class = Path.IsNull() ? nullptr : FindObject<UClass>(Path);
                        return Class && Class->IsChildOf(UActorComponent::StaticClass()) ? Class : nullptr;
                    }
                }
                """);
        else
            code.AppendLine("    default: return nullptr;\n    }\n}");
        code.AppendLine("static int32 CDECL AddNamedComponent(uint64 Key, uint16 Kind, const TCHAR* Name, int32 Length, uint64* Out)\n{");
        code.AppendLine("    switch (Kind)\n    {");
        for (int i = 0; i < components.Length; i++)
        {
            if (components[i].CreationHeader != null || components[i].RuntimeSpawnable == true)
                code.AppendLine($"    case {i + 1}: // {components[i].Name}");
        }
        code.AppendLine("        break;\n    default: return -3;\n    }");
        code.AppendLine("    return AddRuntimeComponent(Key, ResolveComponentClass(Kind), Name, Length, Out);\n}");
        code.AppendLine("static int32 CDECL AddComponent(uint64 Key, uint16 Kind, uint64* Out)\n{");
        code.AppendLine("    return AddNamedComponent(Key, Kind, nullptr, 0, Out);\n}");
        code.AppendLine("static int32 CDECL ComponentKind(uint64 Key, uint16* Out)\n{");
        code.AppendLine("    UActorComponent* Component = ResolveActorComponent(Key);");
        code.AppendLine("    if (!Component) return -1;");
        code.AppendLine("    if (!Out) return -2;");
        // Index external types by path so a later module load can never leave a stale class pointer.
        if (reflected)
            code.AppendLine($$"""
                    static const TMap<FTopLevelAssetPath, uint16> ExternalKinds = []
                    {
                        TMap<FTopLevelAssetPath, uint16> Result;
                        for (int32 Index = 1; Index <= {{components.Length}}; ++Index)
                        {
                            const uint16 Kind = static_cast<uint16>(Index);
                            const FTopLevelAssetPath Path = ExternalComponentPath(Kind);
                            if (!Path.IsNull()) Result.Add(Path, Kind);
                        }
                        return Result;
                    }();
                """);
        code.AppendLine($$"""
                static const TMap<const UClass*, uint16> Kinds = []
                {
                    TMap<const UClass*, uint16> Result;
                    Result.Reserve({{components.Length}});
                    for (int32 Index = 1; Index <= {{components.Length}}; ++Index)
                    {
                        const uint16 Kind = static_cast<uint16>(Index);
                        {{(reflected ? "if (ExternalComponentPath(Kind).IsNull()) " : "")}}Result.Add(ResolveComponentClass(Kind), Kind);
                    }
                    return Result;
                }();
                for (const UClass* Type = Component->GetClass(); Type; Type = Type->GetSuperClass())
                {
                    if (const uint16* Kind = Kinds.Find(Type))
                    {
                        *Out = *Kind;
                        return 0;
                    }
            """);
        if (reflected)
            code.AppendLine("""
                        if (const uint16* Kind = ExternalKinds.Find(Type->GetClassPathName()))
                        {
                            *Out = *Kind;
                            return 0;
                        }
                """);
        code.AppendLine("""
                }
                return -3;
            }
            """);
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
