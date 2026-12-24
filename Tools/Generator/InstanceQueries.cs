namespace Orbit.Generator;

internal static class InstanceQueries
{
    internal static ActorEmitter.Conversion? TryConvert(Method method, int slot)
    {
        if (method.Owner != "UInstancedStaticMeshComponent" || method.Result != "TArray<int32>") return null;
        bool sphere = method is { Name: "GetInstancesOverlappingSphere", Args: ["FVector const&", "float", "bool"] };
        if (!sphere && method is not { Name: "GetInstancesOverlappingBox", Args: ["FBox const&", "bool"] }) return null;

        string parameters = sphere ? "const FOrbitVector* Center, float Radius" : "const FOrbitVector* Min, const FOrbitVector* Max";
        string invalid = sphere
            ? "!Finite(Center) || !FMath::IsFinite(Radius) || Radius < 0"
            : "!Finite(Min) || !Finite(Max) || Min->X > Max->X || Min->Y > Max->Y || Min->Z > Max->Z";
        string query = sphere ? "ToVector(*Center), Radius" : "FBox(ToVector(*Min), ToVector(*Max))";
        string declaration = sphere
            ? "FVector center, float radius, bool sphereInWorldSpace = true"
            : "FVector min, FVector max, bool boxInWorldSpace = true";
        string validation = sphere
            ? "center.Validate();\n        if (!float.IsFinite(radius) || radius < 0) throw new ArgumentOutOfRangeException(nameof(radius));"
            : "min.Validate();\n        max.Validate();\n        if (min.X > max.X || min.Y > max.Y || min.Z > max.Z) throw new ArgumentOutOfRangeException(nameof(max));";
        string args = sphere ? "&center, radius, (byte)(sphereInWorldSpace ? 1 : 0)" : "&min, &max, (byte)(boxInWorldSpace ? 1 : 0)";

        // Only read-only queries can be retried. Publish a copy of the final snapshot, never UE's TArray storage.
        return new(
            $"{parameters}, uint8 WorldSpace, int32* Buffer, int32 Capacity, int32* Count",
            $$"""
            if (!Buffer || !Count || Capacity < 0 || Capacity > MaxWorldArrayUnits || WorldSpace > 1) return -2;
                const auto Finite = [](const FOrbitVector* V) {
                    return V && FMath::IsFinite(V->X) && FMath::IsFinite(V->Y) && FMath::IsFinite(V->Z);
                };
                if ({{invalid}}) return -2;
                const TArray<int32> Values = Target->{{method.Name}}({{query}}, WorldSpace != 0);
                if (Values.Num() > MaxWorldArrayUnits) return -2;
                *Count = Values.Num();
                if (*Count > Capacity) return 1;
                if (*Count) FMemory::Memcpy(Buffer, Values.GetData(), *Count * sizeof(int32));
            """,
            $"int[] {method.Name}({declaration})",
            $$"""
            {{validation}}
                    var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, {{(sphere ? "float" : "FVector*")}}, byte, int*, int, int*, int>)_world.Function({{slot}});
                    Span<int> buffer = stackalloc int[64];
                    int[]? retry = null;
                    while (true)
                    {
                        int count = -1;
                        int status;
                        fixed (int* data = buffer)
                            status = call(_key, {{args}}, data, buffer.Length, &count);
                        if (status == 1)
                        {
                            if (retry != null || count <= buffer.Length || count > 65536)
                                throw new InvalidOperationException("UE requested an invalid or unstable array length.");
                            retry = new int[count];
                            buffer = retry;
                            continue;
                        }
                        Check(status);
                        if ((uint)count > (uint)buffer.Length)
                            throw new InvalidOperationException("UE returned an invalid array length.");
                        return retry != null && retry.Length == count ? retry : buffer[..count].ToArray();
                    }
            """);
    }
}
