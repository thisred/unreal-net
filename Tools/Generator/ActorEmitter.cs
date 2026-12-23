using System.Text;

namespace Orbit.Generator;

internal static class ActorEmitter
{
    internal static readonly string[] Adapters = ["SpawnTargetPoint", "ActorIsValid", "DestroyActor"];

    private sealed record Conversion(string Parameters, string Native, string Declaration, string Body);

    internal static void EmitNative(StringBuilder code, Method[] methods)
    {
        for (int i = 0; i < methods.Length; i++)
        {
            Method method = methods[i];
            var conversion = ConvertMethod(method, Adapters.Length + i);
            code.AppendLine($"static int32 CDECL AActor_{method.Name}(uint64 Key, {conversion.Parameters})");
            code.AppendLine("{");
            code.AppendLine("    AActor* Target = ResolveActor(Key);");
            code.AppendLine("    if (!Target) return -1;");
            code.AppendLine($"    {conversion.Native}");
            code.AppendLine("    return 0;");
            code.AppendLine("}");
        }
    }

    internal static void EmitManaged(StringBuilder code, Method[] methods)
    {
        code.AppendLine("\npublic sealed partial class ActorWorld\n{");
        code.AppendLine($"    internal const int FunctionCount = {Adapters.Length + methods.Length};");
        for (int i = 0; i < Adapters.Length; i++)
        {
            code.AppendLine($"    internal const int {Adapters[i]}Slot = {i};");
        }
        code.AppendLine("}\n\npublic sealed partial class AActor\n{");
        for (int i = 0; i < methods.Length; i++)
        {
            var conversion = ConvertMethod(methods[i], Adapters.Length + i);
            code.AppendLine($"    public {conversion.Declaration}\n    {{\n        {conversion.Body}\n    }}");
        }
        code.AppendLine("}");
    }

    private static Conversion ConvertMethod(Method method, int slot)
    {
        var (_, name, result, args) = method;
        string managed = name.StartsWith("K2_", StringComparison.Ordinal) ? name[3..] : name;
        return (result, args) switch
        {
            ("FVector", []) => new("FOrbitVector* Out", $"*Out = FromVector(Target->{name}());",
                $"FVector {managed}()", $"return ReadVector({slot});"),
            ("void", ["FVector"]) => new("const FOrbitVector* Value", $"Target->{name}(ToVector(*Value));",
                $"void {managed}(FVector value)", $"WriteVector({slot}, value);"),
            ("bool", ["FVector", "bool", "out FHitResult&", "bool"]) when name == "K2_SetActorLocation" =>
                new("const FOrbitVector* Position, uint8 Teleport, uint8* Out",
                    "FHitResult Hit;\n    *Out = Target->K2_SetActorLocation(ToVector(*Position), false, Hit, Teleport != 0) ? 1 : 0;",
                    "bool SetActorLocation(FVector position, bool teleport = false)",
                    $"return Move({slot}, position, teleport);"),
            ("bool", []) => new("uint8* Out", $"*Out = Target->{name}() ? 1 : 0;",
                $"bool {managed}()", $"return ReadBool({slot});"),
            ("void", ["bool"]) => new("uint8 Value", $"Target->{name}(Value != 0);",
                $"void {managed}(bool value)", $"WriteBool({slot}, value);"),
            ("AActor*", []) => new("uint64* Out", $"AActor* Value = Target->{name}();\n" +
                "    *Out = FindActorKey(Value);\n    if (Value && !*Out) return -3;",
                $"AActor? {managed}()", $"return ReadActor({slot});"),
            ("void", ["AActor*"]) when name == "SetOwner" =>
                new("uint64 Value", "AActor* Owner = Value ? ResolveActor(Value) : nullptr;\n" +
                    "    if (Value && !Owner) return -1;\n    if (Owner && Owner->IsOwnedBy(Target)) return -2;\n" +
                    "    Target->SetOwner(Owner);",
                    "void SetOwner(AActor? owner)", $"WriteActor({slot}, owner);"),
            ("float", ["const AActor*"]) => new("uint64 Value, float* Out",
                "AActor* Other = ResolveActor(Value);\n    if (!Other) return -1;\n" +
                $"    *Out = Target->{name}(Other);", $"float {managed}(AActor other)",
                $"return ReadFloat({slot}, other);"),
            _ => throw new InvalidDataException($"No converter for {result} AActor.{name}({string.Join(", ", args)}).")
        };
    }
}
