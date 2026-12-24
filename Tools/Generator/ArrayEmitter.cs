namespace Orbit.Generator;

internal static class ArrayEmitter
{
    internal static ActorEmitter.Conversion? TryConvert(Method method, int slot)
    {
        var (owner, name, result, args) = method;
        if (owner == "UInstancedStaticMeshComponent")
            return InstanceEmitter.TryBatch(method, slot);
        string managed = name.StartsWith("K2_", StringComparison.Ordinal) ? name[3..] : name;
        string key = owner == "AActor" ? "Id.Key" : "_key";
        if (owner == "UPrimitiveComponent" && result == "void" && args is ["int32", "TArray<float> const&"] &&
            name is "SetCustomPrimitiveDataFloatArray" or "SetDefaultCustomPrimitiveDataFloatArray")
        {
            return new("int32 Index, const float* Data, int32 Count",
                "TArray<float> Values;\n" +
                "    if (!ReadPrimitiveFloats(Index, Data, Count, Values)) return -2;\n" +
                $"    Target->{name}(Index, Values);",
                $"void {managed}(int dataIndex, float[] values)", $"WritePrimitiveFloats({slot}, dataIndex, values);");
        }

        string type;
        string native;
        string parameter = "";
        string option = "";
        if (args.Length == 0)
        {
            type = result;
            native = $"const auto Values = Target->{name}();";
        }
        else if (result == "void")
        {
            string output;
            string arguments;
            switch (args)
            {
                case [var single]:
                    output = single;
                    arguments = "Values";
                    break;
                case [var children, "bool"] when method.Key == "AActor.GetAllChildActors":
                    output = children;
                    arguments = "Values, Option != 0";
                    parameter = "bool includeDescendants = true";
                    option = ", includeDescendants";
                    break;
                case [var actors, "bool", "bool"] when method.Key == "AActor.GetAttachedActors":
                    output = actors;
                    arguments = "Values, true, Option != 0";
                    parameter = "bool recursivelyIncludeAttachedActors = false";
                    option = ", recursivelyIncludeAttachedActors";
                    break;
                case ["bool", var components] when method.Key == "USceneComponent.GetChildrenComponents":
                    output = components;
                    arguments = "Option != 0, Values";
                    parameter = "bool includeAllDescendants";
                    option = ", includeAllDescendants";
                    break;
                default:
                    return null;
            }
            if (!output.StartsWith("out TArray<", StringComparison.Ordinal) || !output.EndsWith('&'))
            {
                return null;
            }
            type = output[4..^1];
            native = $"{type} Values;\n    Target->{name}({arguments});";
        }
        else
        {
            return null;
        }
        string? element = type switch
        {
            "TArray<AActor*>" => "AActor",
            "TArray<USceneComponent*>" => "USceneComponent",
            "TArray<UPrimitiveComponent*>" => "UPrimitiveComponent",
            "TArray<FName>" => "string",
            _ => null
        };
        if (element == null)
        {
            return null;
        }
        string read = element == "string" ? "ReadNameArray" : $"ReadObjectArray<{element}>";
        string flag = option.Length == 0 ? "uint8" : "uint8 Option";
        return new($"{flag}, void* Buffer, int32 Capacity, int32* Count",
            native + "\n    const int32 Status = CopyWorldArray(Values, Buffer, Capacity, Count);\n" +
            "    if (Status != 0) return Status;",
            $"{element}[] {managed}({parameter})", $"return _world.{read}({slot}, {key}, Check{option});");
    }
}
