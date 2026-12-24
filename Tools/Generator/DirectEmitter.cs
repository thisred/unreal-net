namespace Orbit.Generator;

internal sealed class DirectEmitter(EnumCatalog enums, IReadOnlySet<string> components)
{
    private const int MaxTextLength = 65536;

    private static readonly HashSet<string> Keywords = new((
        "abstract as base bool break byte case catch char checked class const continue decimal default delegate do " +
        "double else enum event explicit extern false finally fixed float for foreach goto if implicit in int " +
        "interface internal is lock long namespace new null object operator out override params private protected " +
        "public readonly ref return sbyte sealed short sizeof stackalloc static string struct switch this throw " +
        "true try typeof uint ulong unchecked unsafe ushort using virtual void volatile while").Split(' '), StringComparer.Ordinal);

    internal static string EscapeName(string name) => Keywords.Contains(name) ? "@" + name : name;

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

    internal static ActorEmitter.Conversion? TryConvert(Method method, int slot, EnumCatalog enums,
        IReadOnlySet<string> components, bool reflected = false)
    {
        if (reflected && (!Identifier(method.Name) || method.ParameterNames!.Any(p => !Identifier(p)) ||
            method.ParameterNames!.Distinct(StringComparer.OrdinalIgnoreCase).Count() != method.Args.Length))
            return null;
        var emitter = new DirectEmitter(enums, components);
        bool library = method.LibraryModule != null;
        emitter._values.Add(library ? "world.LibraryMount" : method.Owner == "AActor" ? "Id.Key" : "_key");
        var used = new HashSet<string>(StringComparer.Ordinal) { "_key", "_world" };
        if (library)
        {
            used.Add("world");
            emitter._declarations.Add("ActorWorld world");
            emitter._before.Add("ArgumentNullException.ThrowIfNull(world);");
        }
        bool dimension = method is { Owner: "UCapsuleComponent", Name: "SetCapsuleSize" or "SetCapsuleRadius" or "SetCapsuleHalfHeight" }
            or { Owner: "USphereComponent", Name: "SetSphereRadius" };
        for (int i = 0; i < method.Args.Length; i++)
        {
            string raw = method.ParameterNames![i];
            if (raw.Length > 1 && raw[0] == 'b' && char.IsAsciiLetterUpper(raw[1]))
            {
                raw = raw[1..];
            }
            string parameter = raw.Length > 0 ? char.ToLowerInvariant(raw[0]) + raw[1..] : $"arg{i}";
            string type = method.Args[i];
            if (reflected && type is "const int32" or "const float" or "const double" or "const bool")
                type = type[6..];
            if (parameter.StartsWith("__", StringComparison.Ordinal) || !used.Add(parameter) ||
                !emitter.AddArgument(type, i, parameter, dimension, InstanceEmitter.HasDefault(method, i)))
            {
                return null;
            }
        }
        string call = $"Target->{method.Name}({string.Join(", ", emitter._arguments)})";
        if (reflected)
        {
            if (!emitter.BuildReflectedCall(method, out call)) return null;
        }
        else if (method.Owner == "UInstancedStaticMeshComponent")
            call = InstanceEmitter.Guard(method, call, emitter._native);
        string? result = emitter.AddResult(method.Result, call);
        if (result == null)
        {
            return null;
        }
        string name = method.Name.StartsWith("K2_", StringComparison.Ordinal) ? method.Name[3..] : method.Name;
        emitter._types.Add("int");
        string context = library ? "world" : "_world";
        emitter._before.Add($"var __call = (delegate* unmanaged[Cdecl]<{string.Join(", ", emitter._types)}>){context}.Function({slot});");
        emitter._before.AddRange(emitter._pins);
        string invoke = $"Check(__call({string.Join(", ", emitter._values)}));";
        if (library) invoke = "AActor." + invoke;
        if (emitter._pins.Count > 0)
        {
            invoke = "{\n            " + invoke + "\n        }";
        }
        emitter._before.Add(invoke);
        return new(string.Join(", ", emitter._parameters), string.Join("\n    ", emitter._native.Concat(emitter._outputs)),
            $"{result} {name}({string.Join(", ", emitter._declarations)})",
            string.Join("\n        ", emitter._before.Concat(emitter._after)));
    }

    internal static bool Identifier(string name) => !string.IsNullOrEmpty(name) && char.IsAsciiLetter(name[0]) &&
        name.All(c => char.IsAsciiLetterOrDigit(c) || c == '_');

    // Reuse direct bindings' argument validation, marshalling and return conversion.
    // Only the invocation itself depends on whether OrbitBridge links to the owner.
    private bool BuildReflectedCall(Method method, out string call)
    {
        call = "Target->ProcessEvent(Function, Data)";
        string returns = method.Result == "void" ? "false" : "true";
        string library = method.LibraryModule == null ? "" : ", true";
        _native.Add($"UFunction* Function = ReflectedCall::Resolve(Target, TEXT(\"{method.Name}\"), {method.Args.Length}, {returns}{library});");
        _native.Add("if (!Function) return -3;");
        _native.Add("FStructOnScope Frame(Function);");
        _native.Add("uint8* Data = Frame.GetStructMemory();");
        for (int i = 0; i < method.Args.Length; i++)
        {
            if (Field(method.Args[i]) is not { } field) return false;
            _native.Add($"if (!ReflectedCall::Input<{field}>(Function, Data, TEXT(\"{method.ParameterNames![i]}\"), {_arguments[i]})) return -3;");
        }
        if (method.Result == "void") return true;
        if (Field(method.Result) is not { } result) return false;
        _native.Add($"const auto* Return = CastField<{result}>(Function->GetReturnProperty());");
        _native.Add("if (!Return || Return->ArrayDim != 1) return -3;");
        if (result == "FStructProperty")
            _native.Add($"if (Return->Struct != TBaseStructure<{method.Result}>::Get()) return -3;");
        _native.Add(call + ";");
        call = result == "FStructProperty"
            ? $"(*Return->ContainerPtrToValuePtr<{method.Result}>(Data))"
            : "Return->GetPropertyValue_InContainer(Data)";
        return true;

        static string? Field(string type) => type switch
        {
            "int32" or "const int32" => "FIntProperty",
            "float" or "const float" => "FFloatProperty",
            "double" or "const double" => "FDoubleProperty",
            "bool" or "const bool" => "FBoolProperty",
            "FName" or "FName const&" or "const FName" => "FNameProperty",
            "FText" or "FText const&" or "const FText" => "FTextProperty",
            "FVector" or "FVector const&" or "FVector2D" or "FVector4" or "FRotator" or "FTransform" or
                "FTransform const&" or "FColor" or "FColor const&" or "const FColor" or "FLinearColor" => "FStructProperty",
            _ => null
        };
    }

    internal static string Explain(Method method, EnumCatalog enums, IReadOnlySet<string> components)
    {
        var unsupported = method.Args.Append(method.Result).Where(t => ManagedType(t, enums, components) == null).Distinct().ToArray();
        return unsupported.Length == 0 ? "参数方向或组合尚未适配" : "缺少类型转换 · " + string.Join("、", unsupported);
    }

    private static bool IsObjectPointer(string type)
    {
        return type is "ULevel*" or "UMaterialInterface*" or "UMaterialInstanceDynamic*" or "UPhysicalMaterial*"
            or "UStaticMesh*" or "UTexture*";
    }

    private static string? ManagedType(string type, EnumCatalog catalog, IReadOnlySet<string> components)
    {
        return type switch
        {
            "void" => "void",
            "int32" or "out int32&" => "int",
            "out float&" => "float",
            "out double&" => "double",
            "bool" or "float" or "double" => type,
            "FName" or "const FName" or "FName const&" => "string",
            "FText" or "const FText" or "FText const&" => "string",
            "FColor" or "const FColor" or "FColor const&" => "FColor",
            "FVector2D" or "FVector4" or "FLinearColor" => type,
            "FVector" or "FVector const&" or "out FVector&" => "FVector",
            "FRotator" or "out FRotator&" => "FRotator",
            "FTransform" or "FTransform const&" or "out FTransform&" => "FTransform",
            "AActor*" or "const AActor*" => "AActor",
            "const UPrimitiveComponent*" => "UPrimitiveComponent",
            _ when type.EndsWith('*') && components.Contains(type[..^1]) => type[..^1],
            _ when IsObjectPointer(type) => type[..^1],
            _ => catalog.ManagedType(type)
        };
    }

    private void Wire(string parameter, string type, string value)
    {
        _parameters.Add(parameter);
        _types.Add(type);
        _values.Add(value);
    }

    private bool AddArgument(string type, int i, string name, bool dimension, bool instanceOption)
    {
        string? managed = ManagedType(type, enums, components);
        if (managed == null || managed == "void")
        {
            return false;
        }
        string arg = $"Arg{i}";
        string local = $"__arg{i}";
        string direction = type.StartsWith("out ", StringComparison.Ordinal) ? "out " : "";
        name = EscapeName(name);
        string nullable = IsObjectPointer(type) ? "?" : "";
        string defaultValue = dimension && type == "bool" && name == "updateOverlaps" ? " = true" :
            instanceOption ? " = false" : "";
        _declarations.Add($"{direction}{managed}{nullable} {name}{defaultValue}");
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
                    string range = dimension ? $" || {name} < 0" : "";
                    _before.Add($"if (!{type}.IsFinite({name}){range}) throw new ArgumentOutOfRangeException(nameof({name}));");
                    if (dimension) _native.Add($"if (!FMath::IsFinite({arg}) || {arg} < 0) return -2;");
                }
                Wire(type + " " + arg, managed, name);
                _arguments.Add(arg);
                break;
            case "FName":
            case "const FName":
            case "FName const&":
                _before.Add($"ArgumentNullException.ThrowIfNull({name});");
                _before.Add($"if ({name}.Length > 1023 || {name}.Contains('\\0')) throw new ArgumentException(\"Invalid UE name.\", nameof({name}));");
                _pins.Add($"fixed (char* {local} = {name})");
                Wire("const TCHAR* " + arg, "char*", local);
                Wire("int32 " + arg + "Length", "int", name + ".Length");
                _native.Add($"if ({arg}Length < 0 || {arg}Length >= NAME_SIZE || ({arg}Length && !{arg})) return -2;");
                _arguments.Add($"{arg}Length ? FName({arg}Length, {arg}) : NAME_None");
                break;
            case "FText":
            case "const FText":
            case "FText const&":
                _before.Add($"ArgumentNullException.ThrowIfNull({name});");
                _before.Add($"if ({name}.Length > {MaxTextLength} || {name}.Contains('\\0')) throw new ArgumentException(\"Invalid UE text.\", nameof({name}));");
                _pins.Add($"fixed (char* {local} = {name})");
                Wire("const TCHAR* " + arg, "char*", local);
                Wire("int32 " + arg + "Length", "int", name + ".Length");
                _native.Add($"if ({arg}Length < 0 || {arg}Length > {MaxTextLength} || ({arg}Length && !{arg})) return -2;");
                _native.Add($"for (int32 Index = 0; Index < {arg}Length; ++Index) if (!{arg}[Index]) return -2;");
                _arguments.Add($"{arg}Length ? FText::FromString(FString({arg}Length, {arg})) : FText::GetEmpty()");
                break;
            case "FColor":
            case "const FColor":
            case "FColor const&":
                // FColor's in-memory channel order depends on the platform.
                foreach (char channel in "RGBA")
                    Wire($"uint8 {arg}{channel}", "byte", $"{name}.{channel}");
                _arguments.Add($"FColor({arg}R, {arg}G, {arg}B, {arg}A)");
                break;
            case "FLinearColor":
            case "FVector2D":
            case "FVector4":
                _before.Add($"{name}.Validate();");
                string scalar = type == "FLinearColor" ? "float" : "double";
                Wire($"const {scalar}* {arg}", managed + "*", "&" + name);
                string channels = string.Join(", ", Enumerable.Range(0, type == "FVector2D" ? 2 : 4).Select(j => $"{arg}[{j}]"));
                _arguments.Add($"{type}({channels})");
                break;
            case "FVector":
            case "FVector const&":
            case "FRotator":
                _before.Add($"{name}.Validate();");
                Wire((type == "FRotator" ? "const double* " : "const FOrbitVector* ") + arg, managed + "*", "&" + name);
                _arguments.Add(type == "FRotator" ? $"FRotator({arg}[0], {arg}[1], {arg}[2])" : $"ToVector(*{arg})");
                break;
            case "FTransform":
            case "FTransform const&":
                _before.Add($"{name}.Validate();");
                Wire("const double* " + arg, "FTransform*", "&" + name);
                _native.Add($"if (!{arg}) return -2;");
                _arguments.Add(MotionEmitter.MakeTransform(arg));
                break;
            case "out FTransform&":
                _before.Add($"FTransform {local};");
                _after.Add($"{name} = {local};");
                Wire("double* " + arg, "FTransform*", "&" + local);
                _native.Add($"if (!{arg}) return -2;");
                _native.Add($"FTransform Value{i} = FTransform::Identity;");
                _arguments.Add($"Value{i}");
                _outputs.Add("{\n    " + MotionEmitter.ReadTransform($"Value{i}", arg) + "\n    }");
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
            case "out int32&":
            case "out float&":
            case "out double&":
                string native = managed == "int" ? "int32" : managed;
                string initial = managed == "int" ? "INDEX_NONE" : "0";
                _before.Add($"{managed} {local};");
                _after.Add($"{name} = {local};");
                Wire($"{native}* {arg}", managed + "*", "&" + local);
                _native.Add($"{native} Value{i} = {initial};");
                _arguments.Add($"Value{i}");
                _outputs.Add($"*{arg} = Value{i};");
                break;
            case "AActor*":
            case "const AActor*":
            case var _ when components.Contains(managed):
                string resolve = managed switch
                {
                    "AActor" => $"ResolveActor({arg})",
                    "UActorComponent" => $"ResolveActorComponent({arg})",
                    "UPrimitiveComponent" => $"ResolvePrimitiveComponent({arg})",
                    "USceneComponent" => $"ResolveSceneComponent({arg})",
                    _ => $"Cast<{managed}>(ResolveActorComponent({arg}))"
                };
                _before.Add($"ArgumentNullException.ThrowIfNull({name});");
                Wire("uint64 " + arg, "ulong", name + (managed == "AActor" ? ".Id.Key" : ".GetNativeKey(_world)"));
                _native.Add($"auto* Object{i} = {resolve};");
                _native.Add($"if (!Object{i}) return -1;");
                _arguments.Add($"Object{i}");
                break;
            case var _ when IsObjectPointer(type):
                Wire("uint64 " + arg, "ulong", $"{name}?.GetNativeKey(_world) ?? 0UL");
                _native.Add($"auto* Object{i} = {arg} ? Cast<{managed}>(ResolveTrackedObject({arg})) : nullptr;");
                _native.Add($"if ({arg} && !Object{i}) return -1;");
                _arguments.Add($"Object{i}");
                break;
            case var _ when enums.ManagedType(type) != null:
                Wire("int32 " + arg, "int", "(int)" + name);
                _before.Add(enums.Validation(type, name));
                _native.Add(enums.NativeValidation(type, arg));
                string rawType = type.StartsWith("const ", StringComparison.Ordinal) ? type[6..] : type;
                _arguments.Add($"static_cast<{rawType}>({arg})");
                break;
            default:
                return false;
        }
        return true;
    }

    private string? AddResult(string type, string call)
    {
        string? managed = ManagedType(type, enums, components);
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
            case "FTransform":
                _before.Add("FTransform __result;");
                Wire("double* Out", "FTransform*", "&__result");
                _native.Add(MotionEmitter.ReadTransform(call));
                _after.Add("return __result;");
                break;
            case "FLinearColor":
                _before.Add("FLinearColor __result;");
                Wire("float* Out", "FLinearColor*", "&__result");
                _native.Add($"const FLinearColor Value = {call};");
                _native.Add("Out[0] = Value.R; Out[1] = Value.G; Out[2] = Value.B; Out[3] = Value.A;");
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
            case var _ when managed != null && components.Contains(managed):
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
                    _native.Add($"const int32 Result = TrackActorComponent({call}, Out);");
                    _native.Add("if (Result != 0) return Result;");
                    _after.Add($"return __key == 0 ? null : _world.GetComponentProxy<{managed}>(__key);");
                }
                return managed + "?";
            case var _ when IsObjectPointer(type):
                _before.Add("ulong __key;");
                Wire("uint64* Out", "ulong*", "&__key");
                _native.Add($"const int32 Result = TrackObject({call}, Out);");
                _native.Add("if (Result != 0) return Result;");
                _after.Add($"return _world.GetObjectProxy<{managed}>(__key);");
                return managed + "?";
            case var _ when enums.ManagedType(type) != null:
                _before.Add("int __result;");
                Wire("int32* Out", "int*", "&__result");
                _native.Add($"*Out = static_cast<int32>({call});");
                _after.Add($"return ({managed})__result;");
                break;
            default:
                return null;
        }
        return managed;
    }
}
