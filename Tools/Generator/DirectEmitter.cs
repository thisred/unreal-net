namespace Orbit.Generator;

internal sealed class DirectEmitter
{
    private static readonly HashSet<string> Keywords = new((
        "abstract as base bool break byte case catch char checked class const continue decimal default delegate do " +
        "double else enum event explicit extern false finally fixed float for foreach goto if implicit in int " +
        "interface internal is lock long namespace new null object operator out override params private protected " +
        "public readonly ref return sbyte sealed short sizeof stackalloc static string struct switch this throw " +
        "true try typeof uint ulong unchecked unsafe ushort using virtual void volatile while").Split(' '), StringComparer.Ordinal);

    private readonly List<string> _parameters = [];
    private readonly List<string> _types = ["ulong"];
    private readonly List<string> _values = [];
    private readonly List<string> _declarations = [];
    private readonly List<string> _pins = [];
    private readonly List<string> _before = [];
    private readonly List<string> _after = [];
    private readonly List<string> _arguments = [];
    private readonly List<string> _native = [];
    private readonly List<string> _outputs = [];

    internal static ActorEmitter.Conversion? TryConvert(Method method, int slot)
    {
        var emitter = new DirectEmitter();
        emitter._values.Add(method.Owner == "AActor" ? "Id.Key" : "_key");
        var used = new HashSet<string>();
        for (int i = 0; i < method.Args.Length; i++)
        {
            string raw = method.ParameterNames![i];
            if (raw.Length > 1 && raw[0] == 'b' && char.IsAsciiLetterUpper(raw[1]))
            {
                raw = raw[1..];
            }
            string parameter = raw.Length > 0 ? char.ToLowerInvariant(raw[0]) + raw[1..] : $"arg{i}";
            if (parameter.StartsWith("__", StringComparison.Ordinal) || !used.Add(parameter) ||
                !emitter.AddArgument(method.Args[i], i, parameter))
            {
                return null;
            }
        }
        string call = $"Target->{method.Name}({string.Join(", ", emitter._arguments)})";
        string? result = emitter.AddResult(method.Result, call);
        if (result == null)
        {
            return null;
        }
        string name = method.Name.StartsWith("K2_", StringComparison.Ordinal) ? method.Name[3..] : method.Name;
        emitter._types.Add("int");
        emitter._before.Add($"var __call = (delegate* unmanaged[Cdecl]<{string.Join(", ", emitter._types)}>)_world.Function({slot});");
        emitter._before.AddRange(emitter._pins);
        string invoke = $"Check(__call({string.Join(", ", emitter._values)}));";
        if (emitter._pins.Count > 0)
        {
            invoke = "{\n            " + invoke + "\n        }";
        }
        emitter._before.Add(invoke);
        return new(string.Join(", ", emitter._parameters), string.Join("\n    ", emitter._native.Concat(emitter._outputs)),
            $"{result} {name}({string.Join(", ", emitter._declarations)})",
            string.Join("\n        ", emitter._before.Concat(emitter._after)));
    }

    internal static string Explain(Method method)
    {
        var unsupported = method.Args.Append(method.Result).Where(t => ManagedType(t) == null).Distinct().ToArray();
        return unsupported.Length == 0 ? "参数方向或组合尚未适配" : "缺少类型转换 · " + string.Join("、", unsupported);
    }

    private static string? ManagedType(string type)
    {
        return type switch
        {
            "void" => "void",
            "int32" => "int",
            "bool" or "float" or "double" => type,
            "FName" or "const FName" => "string",
            "FVector" or "FVector const&" or "out FVector&" => "FVector",
            "FRotator" or "out FRotator&" => "FRotator",
            "AActor*" or "const AActor*" => "AActor",
            "USceneComponent*" => "USceneComponent",
            "UPrimitiveComponent*" or "const UPrimitiveComponent*" => "UPrimitiveComponent",
            _ => null
        };
    }

    private void Wire(string parameter, string type, string value)
    {
        _parameters.Add(parameter);
        _types.Add(type);
        _values.Add(value);
    }

    private bool AddArgument(string type, int i, string name)
    {
        string? managed = ManagedType(type);
        if (managed == null || managed == "void")
        {
            return false;
        }
        string arg = $"Arg{i}";
        string local = $"__arg{i}";
        string direction = type.StartsWith("out ", StringComparison.Ordinal) ? "out " : "";
        if (Keywords.Contains(name))
        {
            name = "@" + name;
        }
        _declarations.Add($"{direction}{managed} {name}");
        switch (type)
        {
            case "bool":
                Wire("uint8 " + arg, "byte", $"{name} ? (byte)1 : (byte)0");
                _arguments.Add(arg + " != 0");
                break;
            case "int32":
            case "float":
            case "double":
                if (type != "int32")
                {
                    _before.Add($"if (!{type}.IsFinite({name})) throw new ArgumentOutOfRangeException(nameof({name}));");
                }
                Wire(type + " " + arg, managed, name);
                _arguments.Add(arg);
                break;
            case "FName":
            case "const FName":
                _before.Add($"ArgumentNullException.ThrowIfNull({name});");
                _before.Add($"if ({name}.Length > 1023 || {name}.Contains('\\0')) throw new ArgumentException(\"Invalid UE name.\", nameof({name}));");
                _pins.Add($"fixed (char* {local} = {name})");
                Wire("const TCHAR* " + arg, "char*", local);
                Wire("int32 " + arg + "Length", "int", name + ".Length");
                _native.Add($"if ({arg}Length < 0 || {arg}Length >= NAME_SIZE || ({arg}Length && !{arg})) return -2;");
                _arguments.Add($"{arg}Length ? FName({arg}Length, {arg}) : NAME_None");
                break;
            case "FVector":
            case "FVector const&":
            case "FRotator":
                _before.Add($"{name}.Validate();");
                Wire((type == "FRotator" ? "const double* " : "const FOrbitVector* ") + arg, managed + "*", "&" + name);
                _arguments.Add(type == "FRotator" ? $"FRotator({arg}[0], {arg}[1], {arg}[2])" : $"ToVector(*{arg})");
                break;
            case "out FVector&":
            case "out FRotator&":
                _before.Add($"{managed} {local};");
                _after.Add($"{name} = {local};");
                Wire((managed == "FVector" ? "FOrbitVector* " : "double* ") + arg, managed + "*", "&" + local);
                _native.Add($"{managed} Value{i} = {managed}::{(managed == "FVector" ? "ZeroVector" : "ZeroRotator")};");
                _arguments.Add($"Value{i}");
                _outputs.Add(managed == "FVector" ? $"*{arg} = FromVector(Value{i});" :
                    $"{arg}[0] = Value{i}.Pitch; {arg}[1] = Value{i}.Yaw; {arg}[2] = Value{i}.Roll;");
                break;
            case "AActor*":
            case "const AActor*":
            case "USceneComponent*":
            case "UPrimitiveComponent*":
            case "const UPrimitiveComponent*":
                string resolve = managed == "AActor" ? "ResolveActor" : managed == "UPrimitiveComponent" ? "ResolvePrimitiveComponent" : "ResolveSceneComponent";
                _before.Add($"ArgumentNullException.ThrowIfNull({name});");
                Wire("uint64 " + arg, "ulong", name + (managed == "AActor" ? ".Id.Key" : ".NativeKey"));
                _native.Add($"auto* Object{i} = {resolve}({arg});");
                _native.Add($"if (!Object{i}) return -1;");
                _arguments.Add($"Object{i}");
                break;
            default:
                return false;
        }
        return true;
    }

    private string? AddResult(string type, string call)
    {
        string? managed = ManagedType(type);
        switch (type)
        {
            case "void":
                _native.Add(call + ";");
                break;
            case "float":
            case "double":
            case "int32":
            case "bool":
            case "FVector":
                string storage = type == "bool" ? "byte" : managed!;
                string native = type switch { "bool" => "uint8", "FVector" => "FOrbitVector", _ => type };
                _before.Add($"{storage} __result;");
                Wire(native + "* Out", storage + "*", "&__result");
                _native.Add(type switch
                {
                    "bool" => $"*Out = {call} ? 1 : 0;",
                    "FVector" => $"*Out = FromVector({call});",
                    _ => $"*Out = {call};"
                });
                _after.Add(type == "bool" ? "return __result != 0;" : "return __result;");
                break;
            case "FRotator":
                _before.Add("FRotator __result;");
                Wire("double* Out", "FRotator*", "&__result");
                _native.Add($"const FRotator Value = {call};");
                _native.Add("Out[0] = Value.Pitch; Out[1] = Value.Yaw; Out[2] = Value.Roll;");
                _after.Add("return __result;");
                break;
            case "FName":
                _before.Add("char* __text = stackalloc char[1024];");
                _before.Add("int __length;");
                Wire("TCHAR* Text", "char*", "__text");
                Wire("int32* Length", "int*", "&__length");
                _native.Add($"const FString Value = {call}.ToString();");
                _native.Add("if (Value.Len() > 1024) return -2;");
                _native.Add("*Length = Value.Len();");
                _native.Add("FMemory::Memcpy(Text, *Value, Value.Len() * sizeof(TCHAR));");
                _after.Add("return new string(__text, 0, __length);");
                break;
            case "AActor*":
            case "USceneComponent*":
                _before.Add("ulong __key;");
                Wire("uint64* Out", "ulong*", "&__key");
                if (type == "AActor*")
                {
                    _native.Add($"auto* Value = {call};");
                    _native.Add("*Out = FindActorKey(Value);");
                    _native.Add("if (Value && !*Out) return -3;");
                    _after.Add("return __key == 0 ? null : _world.FindActor(new ActorId(__key));");
                }
                else
                {
                    _native.Add($"const int32 Result = TrackSceneComponent({call}, Out);");
                    _native.Add("if (Result != 0) return Result;");
                    _after.Add("return __key == 0 ? null : _world.GetComponentProxy(__key);");
                }
                return managed + "?";
            default:
                return null;
        }
        return managed;
    }
}
