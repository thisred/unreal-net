namespace Orbit.Generator;

internal static class ComponentQueryEmitter
{
    internal static ActorEmitter.Conversion? TryConvert(Method method, int slot)
    {
        const string componentClass = "TSubclassOf<UActorComponent>";
        string? genericName = (method.Name, method.Result, method.Args) switch
        {
            ("GetComponentByClass", "UActorComponent*", [componentClass]) => "GetComponent",
            ("K2_GetComponentsByClass", "TArray<UActorComponent*>", [componentClass]) => "GetComponents",
            ("FindComponentByTag", "UActorComponent*", [componentClass, "FName"]) => "FindComponentByTag",
            ("GetComponentsByTag", "TArray<UActorComponent*>", [componentClass, "FName"]) => "GetComponentsByTag",
            _ => null
        };
        if (genericName == null)
        {
            return null;
        }

        bool tagged = method.Args.Length == 2;
        bool array = method.Result == "TArray<UActorComponent*>";
        string name = method.Name.StartsWith("K2_", StringComparison.Ordinal) ? method.Name[3..] : method.Name;
        string suffix = array ? "[]" : "?";
        string tagParameter = tagged ? "string tag" : "";
        string parameters = tagged ? "uint16 Kind, const TCHAR* Tag, int32 Length, " : "uint16 Kind, const TCHAR*, int32, ";
        parameters += array ? "void* Buffer, int32 Capacity, int32* Count" : "uint64* Out";
        List<string> native =
        [
            "UClass* Class = ResolveComponentClass(Kind);",
            "if (!Class) return -2;",
            "const TSubclassOf<UActorComponent> ComponentClass(Class);"
        ];
        if (tagged)
        {
            native.Add("if (!Tag || Length <= 0 || Length >= NAME_SIZE) return -2;");
            native.Add("const FName Name(Length, Tag, FNAME_Find);");
            native.Add($"if (Name.IsNone()) {{ *{(array ? "Count" : "Out")} = 0; return 0; }}");
        }
        string call = $"Target->{method.Name}(ComponentClass{(tagged ? ", Name" : "")})";
        native.Add(array
            ? $"const int32 Status = CopyWorldArray({call}, Buffer, Capacity, Count);"
            : $"const int32 Status = TrackActorComponent({call}, Out);");
        native.Add("if (Status != 0) return Status;");

        return new(parameters, string.Join("\n    ", native),
            $"UActorComponent{suffix} {name}({componentClass} componentClass{(tagged ? ", " + tagParameter : "")})",
            Body("UActorComponent", "componentClass"),
            $"T{suffix} {genericName}<T>({tagParameter}) where T : UActorComponent",
            Body("T", componentClass + ".Of<T>()"));

        string Body(string type, string value)
        {
            string filter = $"new ComponentFilter({value}{(tagged ? ", tag" : "")})";
            return array
                ? $"return _world.ReadObjectArray<{type}>({slot}, Id.Key, Check, filter: {filter});"
                : $"return _world.ReadComponent<{type}>({slot}, Id.Key, {filter});";
        }
    }
}
