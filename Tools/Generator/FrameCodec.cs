namespace Orbit.Interop;

internal readonly record struct FrameReference(string Kind, bool Managed = false);

// Compiled into the UHT exporter, standalone generator and Roslyn analyzer. A native name,
// exact C# symbol and reflected frame tag must designate the same value in all three paths.
internal sealed record FrameCodec(string Native, string Type, string Accessor, int Kind, string? Field = null,
    string? Path = null, string? PacketCodec = null)
{
    private const string B = "global::Orbit.Bindings.";
    private static readonly FrameCodec[] All =
    [
        new("void", "void", "", 0),
        new("FString", "string", "String", 1),
        Packet("FVector2D", B + "FVector2D", B + "NativeValues.Vector2"),
        Packet("FVector4", B + "FVector4", B + "NativeValues.Vector4"),
        Packet("FQuat", B + "FQuat", B + "NativeValues.Quaternion"),
        Packet("FColor", B + "FColor", B + "NativeValues.Color"),
        Packet("FInstancedStruct", B + "FInstancedStruct", B + "FInstancedStruct"),
        new("FVector", B + "FVector", "LiveVector", 2, "FStructProperty"),
        new("TArray<int32>", "int[]", "IntArray", 3),
        new("AActor*", B + "AActor?", "ActorReference", 4),
        new("int32", "int", "Int32", 6, "FIntProperty"),
        new("float", "float", "Single", 7, "FFloatProperty"),
        new("bool", "bool", "Boolean", 8, "FBoolProperty"),
        new("UObject*", B + "UObject?", "ObjectReference", 9),
        Subclass("AActor", "/Script/Engine.Actor"),
        Subclass("UObject", "/Script/CoreUObject.Object"),
        Subclass("UActorComponent", "/Script/Engine.ActorComponent"),
        Subclass("USceneComponent", "/Script/Engine.SceneComponent"),
        new("TMap<int32,int32>", "global::System.Collections.Generic.Dictionary<int, int>", "IntMap", 12),
        new("TSet<int32>", "global::System.Collections.Generic.HashSet<int>", "IntSet", 13),
        Math("FRotator", 18),
        Math("FTransform", 19),
        Math("FLinearColor", 20),
        Literal("FName", 21),
        Literal("FText", 22),
        new("FGameplayTag", B + "FGameplayTag", $"Struct<{B}FGameplayTag, {B}ScriptText.GameplayTag>", 23),
        new("FGameplayTagContainer", B + "FGameplayTagContainer", $"Struct<{B}FGameplayTagContainer, {B}ScriptText.GameplayTagContainer>", 38),
        new("FPrimaryAssetType", B + "FPrimaryAssetType", $"Struct<{B}FPrimaryAssetType, {B}ScriptText.PrimaryAssetType>", 39),
        new("FPrimaryAssetId", B + "FPrimaryAssetId", $"Struct<{B}FPrimaryAssetId, {B}ScriptText.PrimaryAssetId>", 40)
    ];

    private static FrameCodec Subclass(string name, string path) =>
        new($"TSubclassOf<{name}>", $"{B}TSubclassOf<{B}{name}>", $"Class<{B}{name}>", 24, Path: path);

    private static FrameCodec Math(string name, int kind) =>
        new(name, B + name, $"Struct<{B}{name}, {B}ScriptMath.{name[1..]}>", kind, "FStructProperty");

    private static FrameCodec Literal(string name, int kind) =>
        new(name, B + name, $"Literal<{B}{name}, {B}ScriptText.{name[1..]}>", kind, name + "Property");

    private static readonly Dictionary<string, FrameCodec> NativeNames =
        All.ToDictionary(c => c.Native, StringComparer.Ordinal);
    private static readonly Dictionary<string, FrameCodec> ManagedNames =
        All.ToDictionary(c => c.Type.Replace("global::", ""), StringComparer.Ordinal);

    internal static FrameCodec? FromManaged(string symbol) => ManagedNames.GetValueOrDefault(symbol);
    internal bool IsKey => Native is "int32" or "FName" or "FString" or "int64" or "uint8" ||
        Native.StartsWith("enum:", StringComparison.Ordinal);

    internal bool IsElement => (Kind is 1 or 2 or 4 or 6 or 7 or 8 or 9 or (>= 18 and <= 23) or (>= 29 and <= 32) or 39 or 40) && !Native.Contains('<');

    // Keep the element's exact managed type and its optional Blueprint layout in
    // the constraint. Even an empty container must reject a stale element type.
    private string ElementShape => Kind == 32 ? Path! : Native;
    internal static FrameCodec ArrayOf(FrameCodec item) =>
        Packet($"array<{item.Native}>", item.Type + "[]", $"{B}NativeValues.Sequence<{item.Type}, {item.Element}>")
            with { Path = $"array<{item.ElementShape}>" };

    internal static FrameCodec SetOf(FrameCodec item) =>
        Packet($"set<{item.Native}>", $"global::System.Collections.Generic.HashSet<{item.Type}>",
            $"{B}ScriptContainers.Set<{item.Type}, {item.Element}>")
            with { Path = $"set<{item.ElementShape}>" };

    internal static FrameCodec MapOf(FrameCodec key, FrameCodec value) =>
        Packet($"map<{key.Native},{value.Native}>", $"global::System.Collections.Generic.Dictionary<{key.Type}, {value.Type}>",
            $"{B}ScriptContainers.Map<{key.Type}, {value.Type}, {key.Element}, {value.Element}>")
            with { Path = $"map<{key.ElementShape},{value.ElementShape}>" };

    internal static FrameCodec? FromNative(string name, Func<string, FrameReference?>? referenceKind = null)
    {
        if (NativeNames.TryGetValue(name, out var codec)) return codec;
        if (name.StartsWith("context:", StringComparison.Ordinal) && name.Length is > 8 and < 1032 &&
            name[8..].All(c => char.IsAsciiLetterOrDigit(c) || c == '_'))
            return new(name, B + "ActorWorld", "", 37, Path: name[8..]);
        if (name.StartsWith("latent:", StringComparison.Ordinal) && name.Length is > 7 and < 1031 &&
            name[7..].All(c => char.IsAsciiLetterOrDigit(c) || c == '_'))
            return new(name, B + "UObject", "ObjectReference", 41, Path: name[7..]);
        if (name == "delegate") return new(name, B + "DynamicDelegate", "DynamicDelegate", 36);
        if (name == "double") return Packet(name, "double", B + "NativeValues.Real");
        if (name == "int64") return Packet(name, "long", B + "NativeValues.Integer64");
        if (name == "uint8") return Packet(name, "byte", B + "NativeValues.Byte");
        if (name.EndsWith('>'))
        {
            if (name.Length > 2048 || name.IndexOf('<') != name.LastIndexOf('<')) return null;
            if (name.StartsWith("array<", StringComparison.Ordinal) && FromNative(name[6..^1], referenceKind) is { IsElement: true } item)
                return ArrayOf(item);
            if (name.StartsWith("set<", StringComparison.Ordinal) && FromNative(name[4..^1], referenceKind) is { IsKey: true } element)
                return SetOf(element);
            int comma = name.IndexOf(',');
            if (name.StartsWith("map<", StringComparison.Ordinal) && comma > 4 &&
                FromNative(name[4..comma], referenceKind) is { IsKey: true } key &&
                FromNative(name[(comma + 1)..^1], referenceKind) is { IsElement: true } value)
                return MapOf(key, value);
            return null;
        }
        int colon = name.IndexOf(':');
        if (colon < 0) return null;
        string path = name[(colon + 1)..];
        if (name[..colon] is "class" or "softclass" or "softobject")
        {
            string? target = path switch
            {
                "/Script/Engine.Actor" => B + "AActor",
                "/Script/CoreUObject.Object" => B + "UObject",
                "/Script/Engine.ActorComponent" => B + "UActorComponent",
                "/Script/Engine.SceneComponent" => B + "USceneComponent",
                _ => FromNative((referenceKind?.Invoke(path)?.Kind ?? "object") + ":" + path, referenceKind)?.Type.TrimEnd('?')
            };
            if (target == null) return null;
            var (wrapper, adapter) = name[..colon] switch
            {
                "class" => ("TSubclassOf", "Class"),
                "softclass" => ("TSoftClassPtr", "SoftClass"),
                _ => ("TSoftObjectPtr", "SoftObject")
            };
            return Packet(name, $"{B}{wrapper}<{target}>", $"{B}NativeValues.{adapter}<{target}>");
        }
        if (path.StartsWith("/Game/", StringComparison.Ordinal))
        {
            string? type = BlueprintType(path, name[..colon] is "actor" or "object");
            if (type == null) return null;
            return name[..colon] switch
            {
                "enum" => Packet(name, type, $"{B}NativeValues.Enumeration<{type}>"),
                "struct" => Packet(name, type, type),
                "actor" => new(name, type + "?", $"NativeActor<{type}>", 29, Path: path),
                "object" => new(name, type + "?", $"NativeObject<{type}>", 30, Path: path),
                _ => null
            };
        }
        if (!path.StartsWith("/Script/", StringComparison.Ordinal)) return null;
        var parts = path[8..].Split('.');
        if (parts.Length != 2 || parts.Any(s => s.Length is 0 or >= 1024 ||
            !(char.IsAsciiLetter(s[0]) || s[0] == '_') || !s.All(c => char.IsAsciiLetterOrDigit(c) || c == '_'))) return null;
        if (referenceKind?.Invoke(path) is { Managed: true } reference)
        {
            if (parts[0] != "OrbitBridge" || reference.Kind != name[..colon]) return null;
            // These are views of the native instance, never references to a
            // specific version of the attached gameplay script.
            string prefix = reference.Kind == "actor" ? "A" : "U";
            string type = "global::Orbit.Blueprints.Managed." + prefix + parts[1] + "Proxy";
            return reference.Kind switch
            {
                "actor" => new(name, type + "?", $"NativeActor<{type}>", 29, Path: path),
                "object" => new(name, type + "?", $"NativeObject<{type}>", 30, Path: path),
                "component" => new(name, type + "?", $"NativeComponentView<{type}>", 31, Path: path,
                    PacketCodec: $"{B}NativeValues.ComponentView<{type}>"),
                _ => null
            };
        }
        string module = char.IsAsciiLetterUpper(parts[0][0]) ? parts[0] : "@" + parts[0];
        string view = B + "Native." + module + ".";
        string actor = view + "A" + parts[1] + "Proxy";
        string obj = view + "U" + parts[1] + "Proxy";
        string component = B + "U" + parts[1];
        string enumeration = view + (char.IsAsciiLetterUpper(parts[1][0]) ? "" : "@") + parts[1];
        string structure = view + "F" + parts[1];
        return name[..colon] switch
        {
            "enum" => Packet(name, enumeration, $"{B}NativeValues.Enumeration<{enumeration}>"),
            "struct" => Packet(name, structure, structure),
            "actor" => new(name, actor + "?", $"NativeActor<{actor}>", 29, Path: path),
            "object" => new(name, obj + "?", $"NativeObject<{obj}>", 30, Path: path),
            "component" => new(name, component + "?", $"NativeComponent<{component}>", 31, Path: path),
            _ => null
        };
    }

    internal static string BlueprintIdentifier(string name)
    {
        string id = new(name.Select(c => char.IsLetterOrDigit(c) || c == '_' ? c : '_').ToArray());
        return id.Length == 0 || char.IsDigit(id[0]) ? "_" + id : id;
    }

    // Keep scanner and Roslyn proxy symbols identical, including escaped folder names.
    internal static string? BlueprintType(string path, bool proxy)
    {
        int dot = path.IndexOf('.');
        if (!path.StartsWith("/Game/", StringComparison.Ordinal) || dot is <= 6 or >= 1024 ||
            dot != path.LastIndexOf('.') || path.Length - dot is <= 1 or > 1024 ||
            path.Contains("//", StringComparison.Ordinal) || path[dot - 1] == '/' ||
            path.AsSpan(dot + 1).Contains('/') || (proxy && !path.EndsWith("_C", StringComparison.Ordinal)) ||
            // Permit project package names such as Art+UI. Reject path and packet separators.
            path.Any(c => char.IsWhiteSpace(c) || char.IsControl(c) || c is ':' or '\\' or '"' or '<' or '>' or ',' or '|')) return null;
        var parts = path[6..dot].Split('/');
        return "global::Orbit.Blueprints" + string.Concat(parts[..^1].Select(p => ".@" + BlueprintIdentifier(p))) +
            "." + (proxy ? "" : "@") + BlueprintIdentifier(parts[^1]) + (proxy ? "Proxy" : "");
    }

    private static FrameCodec Packet(string name, string type, string codec) =>
        new(name, type, $"NativePacket<{type}, {codec}>", 32, Path: name, PacketCodec: codec);

    internal string Element => PacketCodec ?? Native switch
    {
        "int32" => B + "ScriptContainers.Integer",
        "float" => B + "NativeValues.Single",
        "bool" => B + "NativeValues.Boolean",
        "FString" => B + "ScriptContainers.Text",
        "FName" or "FText" => B + "ScriptText." + Native[1..],
        "FVector" => B + "NativeValues.Vector",
        "AActor*" => B + "ScriptContainers.ActorReference",
        "UObject*" => B + "ScriptContainers.ObjectReference",
        _ when Kind == 29 => $"{B}NativeValues.Actor<{Type.TrimEnd('?')}>",
        _ when Kind == 30 => $"{B}NativeValues.Object<{Type.TrimEnd('?')}>",
        _ when Kind == 31 => $"{B}NativeValues.Component<{Type.TrimEnd('?')}>",
        "FRotator" or "FTransform" or "FLinearColor" =>
            $"{B}ScriptContainers.Structure<{Type}, {B}ScriptMath.{Native[1..]}>",
        "FPrimaryAssetType" or "FPrimaryAssetId" => $"{B}ScriptContainers.Structure<{Type}, {B}ScriptText.{Native[1..]}>",
        "FGameplayTag" => $"{B}ScriptContainers.Structure<{Type}, {B}ScriptText.GameplayTag>",
        _ => throw new InvalidDataException($"Unsupported nested UE value '{Native}'.")
    };

    internal static string Constraints(IEnumerable<FrameCodec> codecs)
    {
        var paths = codecs.Select(c => c.Path).ToArray();
        return paths.Any(p => p != null) ? ", \"" + string.Join("|", paths) + "\"" : "";
    }

    // The direct ABI additionally has adapters which don't occupy a script frame slot.
    // Only strip qualifiers for input parameters. An output reference needs its own writeback.
    internal static string? DirectField(string name)
    {
        if (name.StartsWith("const ", StringComparison.Ordinal)) name = name[6..];
        if (name.EndsWith(" const&", StringComparison.Ordinal)) name = name[..^7];
        return name switch
        {
            "double" => "FDoubleProperty",
            "FVector2D" or "FVector4" or "FColor" => "FStructProperty",
            _ => FromNative(name)?.Field
        };
    }
}
