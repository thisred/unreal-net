namespace Orbit.Interop;

// Compiled into the UHT exporter, standalone generator and Roslyn analyzer. A native name,
// exact C# symbol and reflected frame tag must designate the same value in all three paths.
internal sealed record FrameCodec(string Native, string Type, string Accessor, int Kind, string? Field = null, string? Path = null)
{
    private const string B = "global::Orbit.Bindings.";
    private static readonly FrameCodec[] All =
    [
        new("void", "void", "", 0),
        new("FString", "string", "String", 1),
        new("FVector", B + "FVector", "LiveVector", 2, "FStructProperty"),
        new("TArray<int32>", "int[]", "IntArray", 3),
        new("AActor*", B + "AActor?", "ActorReference", 4),
        new("int32", "int", "Int32", 6, "FIntProperty"),
        new("float", "float", "Single", 7, "FFloatProperty"),
        new("bool", "bool", "Boolean", 8, "FBoolProperty"),
        new("UObject*", B + "UObject?", "ObjectReference", 9),
        new("TMap<int32,int32>", "global::System.Collections.Generic.Dictionary<int, int>", "IntMap", 12),
        new("TSet<int32>", "global::System.Collections.Generic.HashSet<int>", "IntSet", 13),
        Math("FRotator", 18),
        Math("FTransform", 19),
        Math("FLinearColor", 20),
        Literal("FName", 21),
        Literal("FText", 22),
        new("FGameplayTag", B + "FGameplayTag", $"Struct<{B}FGameplayTag, {B}ScriptText.GameplayTag>", 23)
    ];

    private static FrameCodec Math(string name, int kind) =>
        new(name, B + name, $"Struct<{B}{name}, {B}ScriptMath.{name[1..]}>", kind, "FStructProperty");

    private static FrameCodec Literal(string name, int kind) =>
        new(name, B + name, $"Literal<{B}{name}, {B}ScriptText.{name[1..]}>", kind, name + "Property");

    private static readonly Dictionary<string, FrameCodec> NativeNames =
        All.ToDictionary(c => c.Native, StringComparer.Ordinal);
    private static readonly Dictionary<string, FrameCodec> ManagedNames =
        All.ToDictionary(c => c.Type.Replace("global::", ""), StringComparer.Ordinal);

    internal static FrameCodec? FromManaged(string symbol) => ManagedNames.GetValueOrDefault(symbol);
    internal static FrameCodec? FromNative(string name)
    {
        if (NativeNames.TryGetValue(name, out var codec)) return codec;
        int colon = name.IndexOf(':');
        if (colon < 0) return null;
        string path = name[(colon + 1)..];
        if (!path.StartsWith("/Script/", StringComparison.Ordinal)) return null;
        var parts = path[8..].Split('.');
        if (parts.Length != 2 || parts.Any(s => s.Length is 0 or >= 1024 ||
            !(char.IsAsciiLetter(s[0]) || s[0] == '_') || !s.All(c => char.IsAsciiLetterOrDigit(c) || c == '_'))) return null;
        string module = char.IsAsciiLetterUpper(parts[0][0]) ? parts[0] : "@" + parts[0];
        string view = B + "Native." + module + ".";
        string actor = view + "A" + parts[1] + "Proxy";
        string obj = view + "U" + parts[1] + "Proxy";
        string component = B + "U" + parts[1];
        return name[..colon] switch
        {
            "actor" => new(name, actor + "?", $"NativeActor<{actor}>", 29, Path: path),
            "object" => new(name, obj + "?", $"NativeObject<{obj}>", 30, Path: path),
            "component" => new(name, component + "?", $"NativeComponent<{component}>", 31, Path: path),
            _ => null
        };
    }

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
