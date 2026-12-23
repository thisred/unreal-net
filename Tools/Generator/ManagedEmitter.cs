using System.Text;

namespace Orbit.Generator;

internal static class ManagedEmitter
{
    internal static string Generate(Surface model, WorldBinding[] world, string schema)
    {
        var code = new StringBuilder("#nullable enable\nnamespace Orbit.Bindings;\n\npublic sealed class OrbitPanel\n{\n");
        code.AppendLine($"    public const ulong Schema = 0x{schema}UL;");
        code.AppendLine($"    internal const int FunctionCount = {model.Methods.Length};");
        code.AppendLine("    public ActorWorld? World { get; }");
        foreach (var widget in model.Widgets)
        {
            code.AppendLine($"    public {widget.Type} {widget.Name} {{ get; }}");
        }
        code.AppendLine("\n    internal OrbitPanel(uint mount)\n    {");
        code.AppendLine("        World = WidgetHandle.World;");
        for (int i = 0; i < model.Widgets.Length; i++)
        {
            var widget = model.Widgets[i];
            code.AppendLine($"        {widget.Name} = new {widget.Type}(((ulong)mount << 32) | {i}u);");
        }
        code.AppendLine("    }\n\n    internal void Dispatch(int slot, int signal)\n    {\n        switch (slot)\n        {");
        for (int i = 0; i < model.Widgets.Length; i++)
        {
            var widget = model.Widgets[i];
            if (model.Events.Any(e => e.Owner == widget.Type))
            {
                code.AppendLine($"            case {i}: {widget.Name}.Raise(signal); break;");
            }
        }
        code.AppendLine("            default: throw new ArgumentOutOfRangeException(nameof(slot));\n        }\n    }\n}");
        foreach (string owner in model.Methods.Select(m => m.Owner).Distinct())
        {
            string baseType = owner == "UWidget" ? "WidgetHandle" : "UWidget";
            string modifier = owner == "UWidget" ? "abstract" : "sealed";
            code.AppendLine($"\npublic {modifier} class {owner} : {baseType}\n{{");
            code.AppendLine($"    internal {owner}(ulong key) : base(key) {{ }}");
            for (int i = 0; i < model.Methods.Length; i++)
            {
                if (model.Methods[i].Owner == owner)
                {
                    EmitMethod(code, model.Methods[i], i);
                }
            }
            if (model.Events.Any(e => e.Owner == owner))
            {
                foreach (var signal in model.Events.Where(e => e.Owner == owner))
                {
                    code.AppendLine($"    public event Action? {signal.Name};");
                }
                code.AppendLine("    internal void Raise(int signal)\n    {\n        switch (signal)\n        {");
                for (int i = 0; i < model.Events.Length; i++)
                {
                    code.AppendLine($"            case {i}: {model.Events[i].Name}?.Invoke(); break;");
                }
                code.AppendLine("            default: throw new ArgumentOutOfRangeException(nameof(signal));\n        }\n    }");
            }
            code.AppendLine("}");
        }
        foreach (var definition in model.Enums)
        {
            code.AppendLine($"\npublic enum {definition.ManagedName}\n{{");
            foreach (var item in definition.Values)
            {
                string name = char.IsAsciiLetterUpper(item.Name[0]) ? item.Name : "@" + item.Name;
                code.AppendLine($"    {name} = {item.Value},");
            }
            code.AppendLine("}");
        }
        ActorEmitter.EmitManaged(code, world);
        return code.ToString();
    }

    private static void EmitMethod(StringBuilder code, Method method, int slot)
    {
        var (_, name, result, args) = method;
        var (type, parameters, body) = (result, args) switch
        {
            ("void", ["float"]) => ("void", "float value", $"WriteFloat({slot}, value);"),
            ("void", ["bool"]) => ("void", "bool value", $"WriteBool({slot}, value);"),
            ("void", ["FLinearColor" or "FSlateColor"]) => ("void", "uint rgb", $"WriteColor({slot}, rgb);"),
            ("void", ["FText"]) => ("void", "string value", $"WriteText({slot}, value);"),
            ("float", []) => ("float", "", $"return ReadFloat({slot});"),
            ("bool", []) => ("bool", "", $"return ReadBool({slot});"),
            ("FText", []) => ("string", "", $"return ReadText({slot});"),
            _ => throw new InvalidDataException($"Unsupported managed signature for {name}.")
        };
        code.AppendLine($"\n    public {type} {name}({parameters})\n    {{\n        {body}\n    }}");
    }
}
