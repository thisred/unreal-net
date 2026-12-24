using Conversion = Orbit.Generator.ActorEmitter.Conversion;

namespace Orbit.Generator;

// Mutating operations must never retry to size a buffer. An insertion can produce at most
// one index per input transform, so a single call suffices for both ISM and HISM.
internal static class InstanceEmitter
{
    private const int Limit = 65536;

    internal static bool HasDefault(Method method, int index) =>
        method.Owner == "UInstancedStaticMeshComponent" && method switch
        {
            (_, "AddInstance", "int32", ["FTransform const&", "bool"]) => index >= 1,
            (_, "GetInstanceTransform", "bool", ["int32", "out FTransform&", "bool"]) => index >= 2,
            (_, "UpdateInstanceTransform", "bool", ["int32", "FTransform const&", "bool", "bool", "bool"]) => index >= 2,
            (_, "BatchUpdateInstancesTransform", "bool", ["int32", "int32", "FTransform const&", "bool", "bool", "bool"]) => index >= 3,
            _ => false
        };

    internal static string Guard(Method method, string call, List<string> native)
    {
        // Some derived classes defer updates or silently ignore invalid indices.
        switch (method)
        {
            case (_, "AddInstance", "int32", ["FTransform const&", "bool"]):
                native.Add(CheckGrowth("1"));
                break;
            case (_, "RemoveInstance", "bool", ["int32"]):
            case (_, "UpdateInstanceTransform", "bool", ["int32", "FTransform const&", "bool", "bool", "bool"]):
            case (_, "GetInstanceTransform", "bool", ["int32", "out FTransform&", "bool"]):
                return "Target->IsValidInstance(Arg0) && " + call;
            case (_, "BatchUpdateInstancesTransform", "bool", ["int32", "int32", "FTransform const&", "bool", "bool", "bool"]):
                return "Arg0 >= 0 && Arg1 > 0 && Arg1 <= Target->GetInstanceCount() - Arg0 && " + call;
        }
        return call;
    }

    private static string CheckGrowth(string count) =>
        $"const int64 Total = static_cast<int64>(Target->GetInstanceCount()) + {count};\n" +
        "    if (Total > MAX_int32 || Total * Target->NumCustomDataFloats > MAX_int32) return -2;";

    internal static Conversion? TryBatch(Method method, int slot) => method switch
    {
        (_, "AddInstances", "TArray<int32>", ["TArray<FTransform> const&", "bool", "bool", "bool"]) => Add(slot),
        (_, "BatchUpdateInstancesTransforms", "bool", ["int32", "TArray<FTransform> const&", "bool", "bool", "bool"]) => Update(slot),
        (_, "RemoveInstances", "bool", ["TArray<int32> const&"]) => Remove(slot),
        _ => InstanceQueries.TryConvert(method, slot)
    };

    private static string DecodeTransforms => $$"""
        TArray<FTransform> Transforms;
            Transforms.Reserve(Count);
            for (int32 I = 0; I < Count; ++I)
            {
                const double* Value = Data + I * 10;
                Transforms.Add({{MotionEmitter.MakeTransform("Value")}});
            }
        """;

    private static Conversion Add(int slot) => new(
        "const double* Data, int32 Count, uint8 ReturnIndices, uint8 WorldSpace, uint8 UpdateNavigation, int32* Indices, int32 Capacity",
        $$"""
        if (Count < 0 || Count > {{Limit}} || (Count && !Data)) return -2;
            if (ReturnIndices && (Capacity != Count || (Count && !Indices))) return -2;
            if (!Count) return 0;
            {{CheckGrowth("Count")}}
            {{DecodeTransforms}}
            const TArray<int32> Result = Target->AddInstances(Transforms, ReturnIndices != 0, WorldSpace != 0, UpdateNavigation != 0);
            if (ReturnIndices)
            {
                if (Result.Num() != Count) return -2;
                FMemory::Memcpy(Indices, Result.GetData(), Count * sizeof(int32));
            }
        """,
        "int[] AddInstances(ReadOnlySpan<FTransform> instanceTransforms, bool shouldReturnIndices = true, bool worldSpace = false, bool updateNavigation = true)",
        $$"""
        ArgumentOutOfRangeException.ThrowIfGreaterThan(instanceTransforms.Length, {{Limit}}, nameof(instanceTransforms));
                foreach (ref readonly var transform in instanceTransforms) transform.Validate();
                int[] indices = shouldReturnIndices ? new int[instanceTransforms.Length] : [];
                var call = (delegate* unmanaged[Cdecl]<ulong, FTransform*, int, byte, byte, byte, int*, int, int>)_world.Function({{slot}});
                fixed (FTransform* data = instanceTransforms)
                fixed (int* output = indices)
                {
                    Check(call(_key, data, instanceTransforms.Length, (byte)(shouldReturnIndices ? 1 : 0),
                        (byte)(worldSpace ? 1 : 0), (byte)(updateNavigation ? 1 : 0), output, indices.Length));
                }
                return indices;
        """);

    private static Conversion Update(int slot) => new(
        "int32 Start, const double* Data, int32 Count, uint8 WorldSpace, uint8 Dirty, uint8 Teleport, uint8* Out",
        $$"""
        if (!Out || Count < 0 || Count > {{Limit}} || (Count && !Data)) return -2;
            *Out = 0;
            if (Start < 0 || !Count || Count > Target->GetInstanceCount() - Start) return 0;
            {{DecodeTransforms}}
            *Out = Target->BatchUpdateInstancesTransforms(Start, Transforms, WorldSpace != 0, Dirty != 0, Teleport != 0) ? 1 : 0;
        """,
        "bool BatchUpdateInstancesTransforms(int startInstanceIndex, ReadOnlySpan<FTransform> newInstancesTransforms, bool worldSpace = false, bool markRenderStateDirty = false, bool teleport = false)",
        $$"""
        ArgumentOutOfRangeException.ThrowIfGreaterThan(newInstancesTransforms.Length, {{Limit}}, nameof(newInstancesTransforms));
                foreach (ref readonly var transform in newInstancesTransforms) transform.Validate();
                var call = (delegate* unmanaged[Cdecl]<ulong, int, FTransform*, int, byte, byte, byte, byte*, int>)_world.Function({{slot}});
                byte result;
                fixed (FTransform* data = newInstancesTransforms)
                {
                    Check(call(_key, startInstanceIndex, data, newInstancesTransforms.Length,
                        (byte)(worldSpace ? 1 : 0), (byte)(markRenderStateDirty ? 1 : 0), (byte)(teleport ? 1 : 0), &result));
                }
                return result != 0;
        """);

    private static Conversion Remove(int slot) => new(
        "const int32* Data, int32 Count, uint8* Out",
        $$"""
        if (!Out || Count < 0 || Count > {{Limit}} || (Count && !Data)) return -2;
            *Out = 0;
            if (!Count || Count > Target->GetInstanceCount()) return 0;
            TArray<int32> Indices(Data, Count);
            Indices.Sort(TGreater<int32>());
            for (int32 I = 0; I < Count; ++I)
            {
                if (!Target->IsValidInstance(Indices[I]) || (I && Indices[I] == Indices[I - 1])) return 0;
            }
            *Out = Target->RemoveInstances(Indices) ? 1 : 0;
        """,
        "bool RemoveInstances(ReadOnlySpan<int> instancesToRemove)",
        $$"""
        ArgumentOutOfRangeException.ThrowIfGreaterThan(instancesToRemove.Length, {{Limit}}, nameof(instancesToRemove));
                var call = (delegate* unmanaged[Cdecl]<ulong, int*, int, byte*, int>)_world.Function({{slot}});
                byte result;
                fixed (int* data = instancesToRemove)
                {
                    Check(call(_key, data, instancesToRemove.Length, &result));
                }
                return result != 0;
        """);
}
