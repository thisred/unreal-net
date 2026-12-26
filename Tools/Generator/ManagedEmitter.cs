using System.Text;
using Orbit.Interop;

namespace Orbit.Generator;

internal static class ManagedEmitter
{
    internal static string Generate(Surface model, WorldBinding[] world, string schema, List<CoverageRow> proxies)
    {
        var code = new StringBuilder("#nullable enable\nnamespace Orbit.Bindings");
        code.Append(model.NativeClasses is { Length: > 0 } ? "\n{\n" : ";\n");
        code.Append("\npublic sealed class OrbitPanel\n{\n");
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
        EmitComponents(code, model.Components);
        ActorEmitter.EmitManaged(code, world);
        foreach (var group in (model.FrameCalls ?? []).GroupBy(m => m.Owner))
        {
            code.AppendLine($"\npublic partial class {Identifier(group.Key)}\n{{");
            foreach (var (owner, module, member) in group)
            {
                var path = $"/Script/{module}.{owner[1..]}";
                EmitNativeCall(code, member.Name, FrameDeclaration(member), NativeCodec(member.Type), member.Parameters!,
                    $"{Bindings}BlueprintProxy.OpenComponent(this, \"{path}\", ");
            }
            code.AppendLine("}");
        }
        var hooks = (model.NativeHooks ?? []).ToLookup(h => (h.Module, h.Owner));
        foreach (var root in new[] { "AActor", "UActorComponent", "USceneComponent" })
        {
            if (!hooks.Contains(("Engine", root))) continue;
            code.AppendLine($"\npublic partial class {root}\n{{");
            EmitOverrides(code, hooks[("Engine", root)]);
            code.AppendLine("}");
        }
        var events = (model.NativeEvents ?? []).ToLookup(e => (e.Module, e.Owner));
        foreach (var group in events.Where(g => g.First().Component))
        {
            code.AppendLine($"\npublic partial class {Identifier(group.Key.Owner)}\n{{");
            foreach (var signal in group) EmitNativeEvent(code, signal, proxies);
            code.AppendLine("}");
        }
        if (model.NativeClasses is { Length: > 0 } classes)
        {
            if (classes.Any(c => c.Path == "/Script/Engine.Pawn" &&
                c.Members.Any(m => m.Name == "SpawnDefaultController" && m.Parameters is { Length: 0 } && m.Type == "void")))
                code.AppendLine("public partial class APawn { public void SpawnDefaultController() => this.As<global::Orbit.Bindings.Native.Engine.APawnProxy>().SpawnDefaultController(); }");
            code.AppendLine("}");
            foreach (var value in model.ValueTypes ?? [])
                EmitNativeValue(code, value);
            EmitNativeClasses(code, classes, proxies, events,
                (model.Libraries ?? []).Where(l => l.AsyncFactory).Select(l => l.Path).ToHashSet(StringComparer.Ordinal));
            foreach (var library in model.Libraries ?? []) EmitLibrary(code, library, proxies);
            EmitNativeBases(code, model.NativeBases ?? [], hooks, classes);
        }
        return code.ToString();
    }

    // Orbit.Bindings builds before the game's source generators. Emit direct calls to the same
    // validated reflection bridge used by hand-written [BlueprintProxy] declarations.
    private const string Bindings = "global::Orbit.Bindings.";
    private static FrameCodec NativeCodec(string type, Func<string, FrameReference?>? referenceKind = null) => FrameCodec.FromNative(type, referenceKind)
        ?? throw new InvalidDataException($"Unsupported native proxy type '{type}'. Run Export-Uht.ps1.");

    internal static void EmitNativeValue(StringBuilder code, ValueTypeInfo value,
        Func<string, FrameReference?>? referenceKind = null, string? layout = null)
    {
        var codec = NativeCodec(value.Descriptor);
        if (codec.Kind != 32 || (!codec.Type.StartsWith(Bindings + "Native.", StringComparison.Ordinal) &&
            !codec.Type.StartsWith("global::Orbit.Blueprints.", StringComparison.Ordinal)))
            throw new InvalidDataException($"Invalid native value type {value.Descriptor}.");
        int dot = codec.Type.LastIndexOf('.');
        string name = codec.Type[(dot + 1)..];
        string Member(string field) => codec.Type.StartsWith("global::Orbit.Blueprints.", StringComparison.Ordinal)
            ? "@" + FrameCodec.BlueprintIdentifier(field) : Identifier(field);
        code.AppendLine($"\nnamespace {codec.Type[8..dot]}\n{{");
        if (layout != null && (layout.Length != 32 || !layout.All(char.IsAsciiHexDigit)))
            throw new InvalidDataException($"Invalid Blueprint layout on {value.Descriptor}.");
        string metadata = layout == null ? "" : $", Layout = \"{layout}\"";
        code.AppendLine($"[{Bindings}NativeReference(\"{value.Descriptor}\"{metadata})]");
        if (value.Values is { Length: > 0 } entries && value.Descriptor.StartsWith("enum:", StringComparison.Ordinal))
        {
            if (value.Flags) code.AppendLine("[global::System.Flags]");
            code.AppendLine($"public enum {name} : long\n{{");
            foreach (var item in entries)
                code.AppendLine($"    {Member(item.Name)} = {item.Value},");
        }
        else if (value.Fields is { Length: > 0 } fields && value.Descriptor.StartsWith("struct:", StringComparison.Ordinal))
        {
            var contract = $"{Bindings}IScriptElement<{name}>";
            bool blueprint = value.Descriptor.StartsWith("struct:/Game/", StringComparison.Ordinal);
            string row = blueprint ? $", {Bindings}ITableRow<{name}>" : "";
            code.AppendLine($"public struct {name} : {contract}{row}\n{{");
            if (blueprint)
            {
                code.AppendLine($"    static string {Bindings}ITableRow<{name}>.RowStructPath => \"{value.Descriptor[7..]}\";");
                if (layout != null)
                    code.AppendLine($"    static string {Bindings}ITableRow<{name}>.RowStructLayout => \"{layout}\";");
                code.AppendLine($"    static {name} {Bindings}IScriptStructCodec<{name}>.Read(ref {Bindings}ScriptStructReader reader) => reader.NativeField<{name}, {name}>();");
                code.AppendLine($"    static void {Bindings}IScriptStructCodec<{name}>.Write({Bindings}ScriptStructWriter writer, {name} value) => writer.NativeField<{name}, {name}>(value);");
            }
            foreach (var field in fields)
                code.AppendLine($"    public {NativeCodec(field.Type, referenceKind).Type} {Member(field.Name)} {{ get; set; }}");
            code.AppendLine($"    static bool {contract}.SupportsWriterReuse => true;");
            code.AppendLine($"    static {name} {contract}.Read(ref {Bindings}ScriptStructReader reader)\n    {{");
            code.AppendLine("        reader.BeginNativeRecord();\n        return new()\n        {");
            foreach (var field in fields)
            {
                var f = NativeCodec(field.Type, referenceKind);
                code.AppendLine($"            {Member(field.Name)} = reader.NativeField<{f.Type}, {f.Element}>(),");
            }
            code.AppendLine("        };\n    }");
            code.AppendLine($"    static void {contract}.Write({Bindings}ScriptStructWriter writer, {name} value)\n    {{");
            code.AppendLine("        writer.BeginNativeRecord();");
            foreach (var field in fields)
            {
                var f = NativeCodec(field.Type, referenceKind);
                code.AppendLine($"        writer.NativeField<{f.Type}, {f.Element}>(value.{Member(field.Name)});");
            }
            code.AppendLine("    }");
        }
        else throw new InvalidDataException($"Missing native value definition {value.Descriptor}.");
        code.AppendLine("}\n}");
    }

    private static string Identifier(string name)
    {
        if (string.IsNullOrEmpty(name) || name.Length >= 1024 || !char.IsAsciiLetter(name[0]) && name[0] != '_' ||
            !name.All(c => char.IsAsciiLetterOrDigit(c) || c == '_'))
            throw new InvalidDataException($"Invalid native proxy identifier '{name}'. Run Export-Uht.ps1.");
        return char.IsAsciiLetterUpper(name[0]) ? name : "@" + name;
    }

    private static void EmitOverrides(StringBuilder code, IEnumerable<NativeHook> hooks)
    {
        foreach (var hook in hooks)
        {
            var function = hook.Function;
            var args = function.Parameters!;
            var result = NativeCodec(function.Type);
            if (hook.Kind is not ("Event" or "Virtual" or "NativeEvent") || args.Length > 16)
                throw new InvalidDataException($"Invalid native hook {function.Name}.");
            Identifier(function.Name);
            int refs = args.Select((p, i) => p.Direction == "const" ? 1 << i : 0).Sum();
            string parameters = string.Join(", ", args.Select(p => $"{NativeCodec(p.Type).Type} {Identifier(p.Name)}"));
            string signature = string.Join(", ", args.Select(a => NativeCodec(a.Type).Kind).Append(result.Kind));
            code.AppendLine($"    [{Bindings}NativeHook(\"{function.Name}\", \"{hook.Kind}\", {(hook.Const ? "true" : "false")}, {refs}, {signature})]");
            string declaration = $"virtual {result.Type} Override_{function.Name}({parameters})";
            if (hook.Kind == "Event")
                code.AppendLine($"    public {declaration}" +
                    (result.Kind == 0 ? " { }" : result.Type == "string" ? " => string.Empty;" : " => default;"));
            else
                EmitNativeCall(code, function.Name, declaration, result, args.Select(p => p with { Direction = null }).ToArray(),
                    $"{Bindings}BlueprintProxy.OpenSuper(this, ");
        }
    }

    private static void EmitNativeBases(StringBuilder code, NativeBase[] roots,
        ILookup<(string Module, string Owner), NativeHook> hooks, NativeClass[] classes)
    {
        var views = classes.Select(c => (c.Module, c.Name, c.Actor)).ToHashSet();
        foreach (var module in roots.GroupBy(r => r.Module))
        {
            code.AppendLine($"\nnamespace Orbit.Bindings.Native.{Identifier(module.Key)}.Bases\n{{");
            foreach (var root in module)
            {
                if (root.Name.Length < 2 || root.Name[0] != (root.Actor ? 'A' : 'U') ||
                    !System.Text.RegularExpressions.Regex.IsMatch(root.Header, @"\A(?:[A-Za-z0-9_]+/)*[A-Za-z0-9_]+\.h\z"))
                    throw new InvalidDataException($"Invalid UE base {root.Name} or header {root.Header}.");
                string name = Identifier(root.Name);
                string kind = root.Actor ? "Actor" : "Object";
                code.Append($"[{Bindings}Native{kind}Base(\"{root.Header}\"");
                foreach (var member in root.Reserved)
                {
                    Identifier(member);
                    code.Append($", \"{member}\"");
                }
                code.Append($", Module = \"{root.Module}\"");
                if (root.Plugin != null)
                {
                    Identifier(root.Plugin);
                    code.Append($", Plugin = \"{root.Plugin}\"");
                }
                code.AppendLine(")]");
                code.AppendLine($"public abstract class {name} : {Bindings}{(root.Actor ? "AActor" : "UObject")}\n{{\n    protected {name}() {{ }}");
                if (views.Contains((root.Module, root.Name, root.Actor)))
                {
                    string proxy = $"global::Orbit.Bindings.Native.{Identifier(root.Module)}.{name}Proxy";
                    code.AppendLine($"    private {proxy}? __orbitView;");
                    code.AppendLine($"    public {proxy} NativeView => __orbitView ??= new(this);");
                }
                EmitOverrides(code, hooks[(root.Module, root.Name)]);
                code.AppendLine("}");
            }
            code.AppendLine("}");
        }
    }

    private static void EmitLibrary(StringBuilder code, NativeLibrary library, List<CoverageRow> rows)
    {
        if (!library.Name.StartsWith('U') || library.Path != $"/Script/{library.Module}.{library.Name[1..]}")
            throw new InvalidDataException($"Invalid function library {library.Path}.");
        string ns = $"Orbit.Bindings.Native.{Identifier(library.Module)}";
        string name = Identifier(library.Name);
        code.AppendLine($"\nnamespace {ns}\n{{\npublic static class {name}\n{{");
        foreach (var call in library.Functions)
        {
            var args = call.Parameters ?? throw new InvalidDataException($"Missing parameters for {library.Path}.{call.Name}.");
            string declaration = FrameDeclaration(call, library: true);
            EmitNativeCall(code, call.Name, declaration, NativeCodec(call.Type), args,
                $"{Bindings}BlueprintProxy.OpenLibrary(__orbitWorld, \"{library.Path}\", ");
            string signature = $"{call.Type} {call.Name}({string.Join(", ", args.Select(a => a.Type + " " + a.Name))})";
            rows.Add(new(library.Name, call.Name, signature, "automatic", library.AsyncFactory ? "UE async factory" : "UE static function", $"{ns}.{name}", declaration)
                { Module = library.Module, IsLibrary = true });
        }
        code.AppendLine("}\n}");
    }

    private static void EmitNativeEvent(StringBuilder code, NativeEvent signal, List<CoverageRow> rows)
    {
        Identifier(signal.Name);
        Identifier(signal.Module);
        Identifier(signal.Owner);
        string path = $"/Script/{signal.Module}.{signal.Owner[1..]}";
        string declaration = $"global::System.IDisposable Subscribe{signal.Name}({Bindings}DynamicDelegate handler)";
        string open = signal.Component ? $"{Bindings}BlueprintProxy.SubscribeComponentEvent(this, \"{path}\", " : "base.SubscribeEvent(";
        code.AppendLine($"    public {declaration} => {open}\"{signal.Name}\", handler);");
        rows.Add(new(signal.Owner, signal.Name, signal.Signature, "automatic", "BlueprintAssignable",
            signal.Component ? signal.Owner : $"Orbit.Bindings.Native.{signal.Module}.{signal.Owner}Proxy", declaration)
            { Module = signal.Module });
    }

    private static void EmitNativeClasses(StringBuilder code, NativeClass[] classes, List<CoverageRow> rows,
        ILookup<(string Module, string Owner), NativeEvent> events, HashSet<string> asyncNodes)
    {
        var paths = new Dictionary<string, NativeClass>(StringComparer.Ordinal);
        foreach (var type in classes)
        {
            Identifier(type.Module);
            Identifier(type.Name);
            if (type.Name.Length < 2 || type.Name[0] != (type.Actor ? 'A' : 'U') ||
                type.Path != $"/Script/{type.Module}.{type.Name[1..]}" || !paths.TryAdd(type.Path, type))
                throw new InvalidDataException($"Invalid or duplicate native proxy path '{type.Path}'. Run Export-Uht.ps1.");
        }

        static string Namespace(NativeClass type) => "Orbit.Bindings.Native." + Identifier(type.Module);
        static string Proxy(NativeClass type) => $"{Namespace(type)}.{type.Name}Proxy";
        foreach (var module in classes.GroupBy(Namespace))
        {
            code.AppendLine($"\nnamespace {module.Key}\n{{");
            foreach (var type in module)
            {
                var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
                {
                    "GetType", "ReferenceEquals", "Equals", "ToString", "GetHashCode", "Finalize", "MemberwiseClone",
                    "Dispatch", "OpenMember", "OpenComponent", "MemberCall", "Target", "SubscribeEvent", type.Name + "Proxy"
                };
                var visited = new HashSet<string>(StringComparer.Ordinal) { type.Path };
                for (var parent = type.Parent; parent != null;)
                {
                    if (!visited.Add(parent) || !paths.TryGetValue(parent, out var ancestor) || ancestor.Actor != type.Actor)
                        throw new InvalidDataException($"Invalid parent '{parent}' of native proxy {type.Path}.");
                    foreach (var field in ancestor.Members) names.Add(field.Name);
                    foreach (var signal in events[(ancestor.Module, ancestor.Name)]) names.Add("Subscribe" + signal.Name);
                    parent = ancestor.Parent;
                }
                string name = type.Name + "Proxy";
                string target = Bindings + (type.Actor ? "AActor" : "UObject");
                string parentType = type.Parent == null ? Bindings + "BlueprintProxy" : "global::" + Proxy(paths[type.Parent]);
                string view = $"{Bindings}INativeView<{name}, {target}>";
                code.AppendLine($"[{Bindings}NativeReference(\"{(type.Actor ? "actor" : "object")}:{type.Path}\")]");
                code.AppendLine($"public class {name} : {parentType}, {view}\n{{");
                if (type.Parent == null)
                    code.AppendLine($"    public new {target} Target => ({target})base.Target;");
                code.AppendLine($"    static {name} {view}.Wrap({target} value) => new(value);");
                code.AppendLine("    [return: global::System.Diagnostics.CodeAnalysis.NotNullIfNotNull(\"value\")]");
                code.AppendLine($"    public static implicit operator {name}?({target}? value) => value is null ? null : new(value);");
                code.AppendLine($"    public {name}({target} target) : this(target, \"{type.Path}\") {{ }}");
                code.AppendLine($"    private protected {name}({target} target, string path) : base(target, path) {{ }}");
                if (asyncNodes.Contains(type.Path) && !visited.Any(p => p != type.Path && asyncNodes.Contains(p)))
                {
                    names.Add("ActivateNode");
                    code.AppendLine("    public void ActivateNode() => base.Dispatch(7, string.Empty, [], 0);");
                }
                foreach (var signal in events[(type.Module, type.Name)])
                    if (names.Add("Subscribe" + signal.Name)) EmitNativeEvent(code, signal, rows);
                foreach (var member in type.Members)
                {
                    string field = Identifier(member.Name);
                    if (!names.Add(member.Name)) continue;
                    var codec = NativeCodec(member.Type);
                    string declaration = $"{codec.Type} {field}";
                    string signature = $"{member.Type} {member.Name}";
                    if (member.Parameters is { } args)
                    {
                        declaration = FrameDeclaration(member);
                        signature += $"({string.Join(", ", args.Select(a =>
                            (a.Direction == null ? "" : a.Direction + " ") + a.Type + " " + a.Name))})";
                        EmitNativeCall(code, member.Name, declaration, codec, args);
                    }
                    else
                    {
                        if (member.Writable == null || codec.Kind == 0)
                            throw new InvalidDataException($"Invalid native property {type.Path}.{field}.");
                        code.AppendLine($"    public {declaration}\n    {{");
                        string constraints = FrameCodec.Constraints([codec]);
                        code.AppendLine($"        get {{ using var __orbitFrame = base.OpenMember(1, \"{member.Name}\", [{codec.Kind}]{constraints}); __orbitFrame.Invoke(); return __orbitFrame[0].Read{codec.Accessor}(); }}");
                        if (member.Writable.Value)
                            code.AppendLine($"        set {{ using var __orbitFrame = base.OpenMember(2, \"{member.Name}\", [{codec.Kind}]{constraints}); __orbitFrame[0].Write{codec.Accessor}(value); __orbitFrame.Invoke(); }}");
                        code.AppendLine("    }");
                        declaration += member.Writable.Value ? " { get; set; }" : " { get; }";
                    }
                    rows.Add(new(type.Name, member.Name, signature, "automatic", "UE 反射", Proxy(type), declaration)
                        { Module = type.Module });
                }
                code.AppendLine("}");
            }
            code.AppendLine("}");
        }
    }

    internal static string FrameDeclaration(NativeMember member, bool library = false)
    {
        if (member.Parameters is not { Length: <= 16 } args || member.Writable != null ||
            args.Any(a => a.Type == "void" || a.Direction is not (null or "ref" or "out") ||
                a.Name.StartsWith("__orbit", StringComparison.Ordinal)) ||
            args.Select(a => a.Name).Distinct(StringComparer.Ordinal).Count() != args.Length)
            throw new InvalidDataException($"Invalid reflected function {member.Name}.");
        string Parameter(NativeParameter arg) => (arg.Direction == null ? "" : arg.Direction + " ") +
            NativeCodec(arg.Type).Type + " " + Identifier(arg.Name);
        var context = args.Where(a => a.Type.StartsWith("context:", StringComparison.Ordinal)).ToArray();
        if (context.Length > (library ? 1 : 0) || context.Any(a => a.Type != "context:" + a.Name || a.Direction != null))
            throw new InvalidDataException($"Invalid WorldContext on {member.Name}.");
        var latent = args.Where(a => a.Type.StartsWith("latent:", StringComparison.Ordinal)).ToArray();
        if (latent.Length != 0)
        {
            if (!library || latent.Length != 1 || latent[0].Type != "latent:" + latent[0].Name ||
                member.Type != "void" || args.Any(a => a.Direction != null || a.Type == "delegate"))
                throw new InvalidDataException($"Unsafe latent signature for {member.Name}.");
            var inputs = args.Except(context).Except(latent).Select(Parameter)
                .Prepend($"{Bindings}ActorWorld __orbitWorld").Append("global::System.Threading.CancellationToken __orbitCancellation = default");
            return $"static global::System.Threading.Tasks.ValueTask {Identifier(member.Name)}({string.Join(", ", inputs)})";
        }
        var parameters = args.Except(context).Select(Parameter);
        if (library) parameters = parameters.Prepend($"{Bindings}ActorWorld __orbitWorld");
        return $"{(library ? "static " : "")}{NativeCodec(member.Type).Type} {Identifier(member.Name)}({string.Join(", ", parameters)})";
    }

    private static void EmitNativeCall(StringBuilder code, string name, string declaration, FrameCodec result,
        NativeParameter[] args, string open = "base.OpenMember(3, ")
    {
        var codecs = args.Select(a => NativeCodec(a.Type)).ToArray();
        var kinds = args.Select((arg, i) => codecs[i].Kind |
            (arg.Direction == "ref" ? 0x40 : arg.Direction == "out" ? 0x80 : 0)).Append(result.Kind);
        code.AppendLine($"    public {declaration}\n    {{");
        code.AppendLine($"        using var __orbitFrame = {open}\"{name}\", [{string.Join(", ", kinds)}]{FrameCodec.Constraints(codecs.Append(result))});");
        int latent = Array.FindIndex(codecs, codec => codec.Kind == 41);
        if (latent >= 0)
        {
            code.AppendLine("        if (__orbitCancellation.IsCancellationRequested) return global::System.Threading.Tasks.ValueTask.FromCanceled(__orbitCancellation);");
            code.AppendLine($"        using var __orbitLatent = new {Bindings}ActorWorld.LatentLease(__orbitWorld, __orbitCancellation);");
            code.AppendLine($"        __orbitFrame[{latent}].WriteObjectReference(__orbitLatent.Target);");
        }
        for (int i = 0; i < args.Length; i++)
            if (args[i].Direction != "out" && codecs[i].Kind is not (37 or 41))
                code.AppendLine($"        __orbitFrame[{i}].Write{codecs[i].Accessor}({Identifier(args[i].Name)});");
        code.AppendLine("        __orbitFrame.Invoke();");
        if (latent >= 0) code.AppendLine("        return __orbitLatent.Commit();");
        if (result.Kind != 0)
            code.AppendLine($"        var __orbitResult = __orbitFrame[16].Read{result.Accessor}();");
        for (int i = 0; i < args.Length; i++)
            if (args[i].Direction != null)
                code.AppendLine($"        var __orbitOut{i} = __orbitFrame[{i}].Read{codecs[i].Accessor}();");
        for (int i = 0; i < args.Length; i++)
            if (args[i].Direction != null)
                code.AppendLine($"        {Identifier(args[i].Name)} = __orbitOut{i};");
        if (result.Kind != 0) code.AppendLine("        return __orbitResult;");
        code.AppendLine("    }");
    }

    private static void EmitComponents(StringBuilder code, ComponentDefinition[] components)
    {
        var legacy = new HashSet<string>(StringComparer.Ordinal) { "UOrbitScriptComponent" };
        foreach (var type in components)
        {
            if (legacy.Contains(type.Parent)) legacy.Add(type.Name);
            if (!legacy.Contains(type.Name))
                code.AppendLine($"\n[NativeReference(\"component:/Script/{type.Module ?? "Engine"}.{type.Name[1..]}\")]");
            if (type.Name is "UActorComponent" or "USceneComponent" or "UPrimitiveComponent")
            {
                code.AppendLine($"public partial class {type.Name} {{ }}");
                continue;
            }
            code.AppendLine($"public partial class {type.Name} : {type.Parent}\n{{");
            code.AppendLine($"    internal {type.Name}(ActorWorld world, ulong key) : base(world, key) {{ }}");
            code.AppendLine("}");
        }

        // Narrow APIs (including the panel project) retain their original base return types.
        string TypeFor(string type, string fallback) => components.Any(c => c.Name == type) ? type : fallback;
        string capsule = TypeFor("UCapsuleComponent", "UPrimitiveComponent");
        string mesh = TypeFor("USkeletalMeshComponent", "UPrimitiveComponent");
        string movement = TypeFor("UCharacterMovementComponent", "UActorComponent");
        code.AppendLine("\npublic partial class ACharacter\n{");
        code.AppendLine($"    public {capsule} GetCapsuleComponent() => Body<{capsule}>(0);");
        code.AppendLine($"    public {mesh} GetMesh() => Body<{mesh}>(1);");
        code.AppendLine($"    public {movement} GetCharacterMovement() => Body<{movement}>(2);");
        code.AppendLine("}");
        code.AppendLine("\ninternal static class ComponentTypes\n{");
        code.AppendLine("    internal static readonly Dictionary<Type, string> CreationHeaders = new()\n    {");
        foreach (var type in components)
        {
            if (type.CreationHeader is { } header)
                code.AppendLine($"        [typeof({type.Name})] = \"{header}\",");
        }
        code.AppendLine("    };");
        code.AppendLine("    internal static UActorComponent Create(ActorWorld world, ulong key, ushort kind)\n    {");
        code.AppendLine("        return kind switch\n        {");
        for (int i = 0; i < components.Length; i++)
        {
            code.AppendLine($"            {i + 1} => new {components[i].Name}(world, key),");
        }
        code.AppendLine("            _ => throw new ArgumentOutOfRangeException(nameof(kind), kind, \"Unknown UE component kind.\")");
        code.AppendLine("        };\n    }");
        code.AppendLine("\n    internal static readonly string[] ClassPaths =\n    [");
        foreach (var type in components)
        {
            string module = type.Module ?? (type.Name.StartsWith("UOrbit", StringComparison.Ordinal) ? "OrbitBridge" : "Engine");
            code.AppendLine($"        \"/Script/{module}.{type.Name[1..]}\",");
        }
        code.AppendLine("    ];");
        code.AppendLine("\n    internal static ushort Kind<T>()\n    {");
        for (int i = 0; i < components.Length; i++)
        {
            code.AppendLine($"        if (typeof(T) == typeof({components[i].Name})) return {i + 1};");
        }
        code.AppendLine("        throw new NotSupportedException($\"No UE component kind is registered for {typeof(T)}.\");");
        code.AppendLine("    }\n}");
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
