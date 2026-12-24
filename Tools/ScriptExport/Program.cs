using System.Reflection;
using System.Runtime.Loader;
using System.Text;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static class Program
{
    public static int Main(string[] args)
    {
        try
        {
            Type[] types;
            string root;
            switch (args)
            {
                case ["--empty", var project]:
                    root = project;
                    types = [];
                    break;
                case ["--assembly" or "--previews", var file, var project, .. var modules]:
                    root = project;
                    types = modules is ["--entry" or "--shared", ..]
                        ? LoadFeatures(file, modules)
                        : LoadTypes([file, .. modules]);
                    if (args[0] == "--previews")
                    {
                        PreviewExport.Write(types, root);
                        return 0;
                    }
                    break;
#if !ORBIT_STANDALONE
                case ["--test"]:
                    SurfaceTests.Run();
                    return 0;
                case [var project] when !project.StartsWith("--", StringComparison.Ordinal):
                    root = project;
                    types = typeof(Game.GameEntry).Assembly.GetTypes();
                    break;
#endif
                default:
                    throw new InvalidDataException("Expected --assembly or --previews <game.dll> <destination> [module.dll ...], or --empty <project-root>.");
            }
            var scripts = SelectScripts(types);
            var editor = args[0] == "--assembly" ? new EditorSchema() : null;
            string output = Generate(scripts, editor);
            if (editor != null)
            {
                WriteIfChanged(Path.Combine(root, "Intermediate/UnrealNet/EditorTypes.json"), editor.Serialize(scripts));
            }
            WriteIfChanged(Path.Combine(root, "Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h"), output);
            return 0;
        }
        catch (Exception error) when (error is InvalidDataException or IOException or BadImageFormatException
            or ReflectionTypeLoadException or TypeLoadException or UnauthorizedAccessException or InvalidOperationException)
        {
            Console.Error.WriteLine(error.Message);
            return 1;
        }
    }

    internal static Type[] SelectScripts(Type[] types)
    {
        var scripts = types.Where(t =>
            t.IsDefined(typeof(OrbitScriptAttribute), false) || t.IsAssignableTo(typeof(ActorScript)) ||
            t.IsDefined(typeof(UClassAttribute), false) || t.IsAssignableTo(typeof(AActor)) ||
            t.IsDefined(typeof(UEnumAttribute), false) || t.IsDefined(typeof(UStructAttribute), false)).ToArray();
        // Native routes have no assembly qualifier. Even a non-script type could shadow a script.
        var routes = scripts.Select(t => t.FullName).ToHashSet(StringComparer.Ordinal);
        foreach (var group in types.Where(t => routes.Contains(t.FullName)).GroupBy(t => t.FullName))
        {
            if (group.Count() > 1)
            {
                string owners = string.Join(", ", group.Select(t => t.Assembly.GetName().Name));
                throw new InvalidDataException($"Ambiguous managed script '{group.Key}' in {owners}.");
            }
        }
        return scripts;
    }

    private static void WriteIfChanged(string path, string content)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        if (!File.Exists(path) || File.ReadAllText(path) != content)
        {
            File.WriteAllText(path, content);
        }
    }

    private static Type[] LoadFeatures(string lobby, string[] modules)
    {
        var files = new List<string> { lobby };
        var entries = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "Orbit.Game" };
        var owners = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase) { ["Orbit.Game"] = "Orbit.Game" };
        string owner = "";
        for (int i = 0; i < modules.Length; i += 2)
        {
            if (i + 1 >= modules.Length) throw new InvalidDataException("Missing module path.");
            var file = modules[i + 1];
            var name = Path.GetFileNameWithoutExtension(file);
            switch (modules[i])
            {
                case "--shared": owner = ""; break;
                case "--entry": owner = name; entries.Add(name); break;
                case "--private" when owner.Length > 0: break;
                default: throw new InvalidDataException($"Unexpected module role {modules[i]}.");
            }
            if (!owners.TryAdd(name, owner)) throw new InvalidDataException($"Duplicate gameplay library {name}.");
            files.Add(file);
        }

        var types = LoadTypes(files.ToArray(), out var assemblies);
        foreach (var assembly in assemblies)
        {
            var name = assembly.GetName().Name!;
            if (!owners.TryGetValue(name, out var group)) throw new InvalidDataException($"Unexpected assembly {name}.");
            foreach (var reference in assembly.GetReferencedAssemblies())
            {
                if (owners.TryGetValue(reference.Name!, out var dependency) && dependency.Length != 0 && group != dependency)
                    throw new InvalidDataException($"{name} cannot reference another gameplay package ({reference.Name}).");
            }
            var local = types.Where(t => t.Assembly == assembly).ToArray();
            if (group.Length == 0 && SelectScripts(local).Length != 0)
                throw new InvalidDataException($"Shared library {name} cannot own world scripts or UE reflection declarations.");
            var candidates = local.Where(t => t.IsVisible && t.IsClass && !t.IsAbstract &&
                !t.ContainsGenericParameters && t.IsAssignableTo(typeof(IGameEntry))).ToArray();
            if (entries.Contains(name)
                ? candidates.Length != 1 || candidates[0].GetConstructor(Type.EmptyTypes) == null
                : candidates.Length != 0)
                throw new InvalidDataException($"Expected one public, parameterless IGameEntry per entry project and none in libraries. Check {name}.");
        }
        return types;
    }

    internal static Type[] LoadTypes(string[] files) => LoadTypes(files, out _);

    private static Type[] LoadTypes(string[] files, out Assembly[] assemblies)
    {
        var paths = files.Select(Path.GetFullPath).ToArray();
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (string path in paths)
        {
            if (!File.Exists(path))
                throw new FileNotFoundException($"Missing game assembly '{path}'.");
            var name = AssemblyName.GetAssemblyName(path);
            if (GameAssemblyContext.Shared(name) != null || !names.Add(name.Name!))
                throw new InvalidDataException($"Duplicate or reserved assembly '{name.Name}' at '{path}'.");
        }

        // Load all explicitly selected modules before resolving their types. Their references
        // then use the very same assemblies we scan, even when their build directories differ.
        var context = new GameAssemblyContext(paths);
        assemblies = paths.Select(context.LoadFromAssemblyPath).ToArray();
        return assemblies.SelectMany(a => a.GetTypes()).ToArray();
    }

    private sealed class GameAssemblyContext(string[] paths) : AssemblyLoadContext
    {
        private readonly AssemblyDependencyResolver[] _dependencies =
            paths.Select(path => new AssemblyDependencyResolver(path)).ToArray();

        internal static Assembly? Shared(AssemblyName name)
        {
            // The exporter's reflection checks require identical attribute and base type identities.
            foreach (var shared in new[] { typeof(AActor).Assembly, typeof(ActorScript).Assembly })
            {
                if (AssemblyName.ReferenceMatchesDefinition(name, shared.GetName()))
                {
                    return shared;
                }
            }
            return null;
        }

        protected override Assembly? Load(AssemblyName name)
        {
            if (Shared(name) is { } shared) return shared;
            foreach (var resolver in _dependencies)
            {
                if (resolver.ResolveAssemblyToPath(name) is { } path) return LoadFromAssemblyPath(path);
            }
            return null;
        }
    }

    internal static string Generate(IEnumerable<Type> types, EditorSchema? editor = null, bool report = true)
    {
        var code = new StringBuilder();
        code.AppendLine("// <auto-generated/>");
        code.AppendLine("#pragma once");
        code.AppendLine("#include \"OrbitCallFrame.h\"");
        code.AppendLine("#include \"OrbitManagedActor.h\"");
        code.AppendLine("#include \"OrbitScriptBuffer.h\"");
        code.AppendLine("#include \"OrbitScriptComponent.h\"");
        var actors = new List<Type>();
        Type? defaultPawn = null, defaultController = null;
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "OrbitManagedActor", "OrbitManagedOwner", "OrbitScriptComponent", "OrbitManagedPawn", "OrbitManagedCharacter",
            "OrbitManagedPlayerController", "OrbitPlayerGameMode", "OrbitHUD", "OrbitScenePreview",
            "Actor", "Pawn", "Character", "Controller", "PlayerController"
        };
        var entries = new List<(Type Type, string Name, ScriptSurface Surface, string Defaults)>();
        var extraHeaders = new HashSet<string>(StringComparer.Ordinal);
        var enums = new Dictionary<Type, ScriptEnum>();
        var structs = new Dictionary<Type, ScriptStruct>();
        var orderedTypes = types.OrderBy(t => t.FullName, StringComparer.Ordinal).ToArray();
        var previews = PreviewExport.Collect(orderedTypes);
        foreach (var type in orderedTypes)
        {
            if (type.IsEnum)
            {
                enums.TryAdd(type, ScriptSurface.DescribeEnum(type));
                continue;
            }
            if (type.IsDefined(typeof(UStructAttribute), false))
            {
                structs.TryAdd(type, ScriptSurface.DescribeStruct(type));
                continue;
            }
            var surface = new ScriptSurface(type);
            ActorDefaultsEmitter.Validate(type, surface);
            string defaults = CharacterDefaultsEmitter.Generate(type, surface, extraHeaders);
            if (surface.Schema == 0)
            {
                continue;
            }
            string name = surface.IsActor ? type.Name : "UOrbit" + type.Name + "Component";
            // UE reflection drops the A or U prefix when registering class names.
            if (!names.Add(name[1..]))
            {
                throw new InvalidDataException($"Duplicate generated UE class {name}.");
            }
            if (surface.IsActor)
            {
                if (surface.DefaultPawn)
                {
                    defaultPawn = SelectDefault(defaultPawn, type, nameof(UClassAttribute.DefaultPawn));
                }
                if (surface.DefaultPlayerController)
                {
                    defaultController = SelectDefault(defaultController, type, nameof(UClassAttribute.DefaultPlayerController));
                }
                actors.Add(type);
                // A preview adds a native construction override, like a native default subobject.
                if (!previews.ContainsKey(type) && !type.IsDefined(typeof(ActorDefaultsAttribute), false) &&
                    surface.ActorClasses.Count == 0 && !surface.Properties.Any(PropertyOptions.HasMetadata))
                    editor?.IncludeActor(type, surface);
            }
            foreach (var enumeration in surface.Enumerations.Values)
            {
                enums.TryAdd(enumeration.Type, enumeration);
            }
            foreach (var structure in surface.Structures.Values)
            {
                structs.TryAdd(structure.Type, structure);
            }
            entries.Add((type, name, surface, defaults));
        }
        bool hasGameMode = defaultPawn != null || defaultController != null;
        if (actors.Any(previews.ContainsKey)) code.AppendLine("#include \"OrbitScenePreview.h\"");
        if (hasGameMode)
        {
            code.AppendLine("#include \"GameFramework/GameModeBase.h\"");
            code.AppendLine("#include \"OrbitHUD.h\"");
        }
        if (entries.Any(entry => entry.Surface.Functions.Any(FunctionEmitter.UsesContainers) ||
            entry.Surface.Properties.Any(p => p.Structure != null || ScriptSurface.UsesContainer(p.Property.PropertyType))))
        {
            code.AppendLine("#include \"UObject/UnrealType.h\"");
        }
        foreach (string header in entries.SelectMany(e => e.Surface.Components).Select(c => c.Header).Concat(extraHeaders)
            .Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal))
        {
            code.AppendLine($"#include \"{header}\"");
        }
        if (entries.Count != 0 || enums.Count != 0 || structs.Count != 0)
        {
            code.AppendLine("#include \"OrbitScriptTypes.generated.h\"");
        }
        var ordered = ScriptSurface.OrderedStructures(structs.Values);
        foreach (var field in ordered.SelectMany(s => s.Fields))
        {
            if (field.Enumeration is { } enumeration)
            {
                enums.TryAdd(enumeration.Type, enumeration);
            }
        }
        foreach (var enumeration in enums.Values.OrderBy(e => e.Type.Name, StringComparer.Ordinal))
        {
            if (!names.Add(enumeration.Type.Name))
            {
                throw new InvalidDataException($"Duplicate generated UE enum {enumeration.Type.Name}.");
            }
            code.AppendLine();
            code.AppendLine("UENUM(BlueprintType)");
            code.AppendLine($"enum class {enumeration.Type.Name} : uint8");
            code.AppendLine("{");
            foreach (var entry in enumeration.Entries)
            {
                code.AppendLine(FormattableString.Invariant($"    {entry.Name} = {entry.Value},"));
            }
            code.AppendLine("};");
        }
        foreach (var structure in ordered)
        {
            if (!names.Add(structure.Type.Name[1..]))
            {
                throw new InvalidDataException($"Duplicate generated UE struct {structure.Type.Name}.");
            }
            EmitStruct(code, structure);
        }
        foreach (var (type, name, surface, defaults) in entries)
        {
            foreach (var method in surface.Functions.Where(m => ScriptSurface.KindOf(m) == FunctionKind.Delegate))
            {
                string signature = DelegateName(name, method);
                if (!names.Add(signature[1..] + "__DelegateSignature"))
                {
                    throw new InvalidDataException($"Duplicate generated UE delegate {signature}.");
                }
                code.AppendLine();
                FunctionEmitter.EmitDelegate(code, method, signature);
            }
            Emit(code, type, name, surface, PreviewExport.Arguments(previews.GetValueOrDefault(type)), defaults);
            if (report)
            {
                string components = surface.Components.Count == 0 ? "" : $" | {surface.Components.Count} default components";
                Console.WriteLine($"{type.FullName} {surface.Schema:X16} | {surface.Properties.Count} properties | {surface.Functions.Count} functions{components}");
            }
        }
        if (hasGameMode)
        {
            EmitPlayerGameMode(code, defaultPawn, defaultController);
        }
        code.AppendLine();
        code.AppendLine("inline UClass* OrbitFindManagedActorClass(const FString& ManagedType)");
        code.AppendLine("{");
        foreach (var actor in actors)
        {
            code.AppendLine($"    if (ManagedType.Equals(TEXT(\"{actor.FullName}\"), ESearchCase::CaseSensitive))");
            code.AppendLine($"        return {actor.Name}::StaticClass();");
        }
        code.AppendLine("    return nullptr;");
        code.AppendLine("}");
        return code.ToString().ReplaceLineEndings("\n");
    }

    private static Type SelectDefault(Type? current, Type next, string role)
    {
        if (current != null)
        {
            throw new InvalidDataException($"Duplicate {role} selections: {current.FullName} and {next.FullName}.");
        }
        return next;
    }

    // Only projects that explicitly select this GameMode use these defaults. UE still owns login and possession.
    private static void EmitPlayerGameMode(StringBuilder code, Type? pawn, Type? controller)
    {
        code.AppendLine();
        code.AppendLine("UCLASS(Blueprintable, BlueprintType)");
        code.AppendLine("class ORBITBRIDGE_API AOrbitPlayerGameMode : public AGameModeBase");
        code.AppendLine("{");
        code.AppendLine("    GENERATED_BODY()");
        code.AppendLine("  public:");
        code.AppendLine("    AOrbitPlayerGameMode(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)");
        code.AppendLine("    {");
        code.AppendLine("        HUDClass = AOrbitHUD::StaticClass();");
        if (pawn != null)
        {
            code.AppendLine($"        DefaultPawnClass = {pawn.Name}::StaticClass();");
        }
        if (controller != null)
        {
            code.AppendLine($"        PlayerControllerClass = {controller.Name}::StaticClass();");
        }
        code.AppendLine("    }");
        code.AppendLine("};");
    }

    private static string DelegateName(string owner, MethodInfo method)
    {
        return $"FOrbit{owner[1..]}_{method.Name}";
    }

    private static void EmitStruct(StringBuilder code, ScriptStruct structure)
    {
        code.AppendLine();
        code.AppendLine("USTRUCT(BlueprintType)");
        code.AppendLine($"struct ORBITBRIDGE_API {structure.Type.Name}");
        code.AppendLine("{");
        code.AppendLine("    GENERATED_BODY()");
        foreach (var field in structure.Fields)
        {
            string init = field.Type switch
            {
                "int32" => " = 0",
                "float" => " = 0.0f",
                "bool" => " = false",
                "FVector" => " = FVector::ZeroVector",
                "TObjectPtr<UObject>" or "TObjectPtr<AActor>" => " = nullptr",
                _ when field.Enumeration is { } e && e.Type.Name == field.Type => $" = {e.Type.Name}::{e.Entries[0].Name}",
                _ => ""
            };
            code.AppendLine();
            code.AppendLine($"    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = \"Orbit|{structure.Type.Name}\")");
            code.AppendLine($"    {field.Type} {field.Name}{init};");
        }
        code.AppendLine("};");
    }

    private static void Emit(StringBuilder code, Type type, string name, ScriptSurface surface, string? preview, string defaults)
    {
        code.AppendLine();
        if (surface.IsActor)
        {
            code.AppendLine("UCLASS(Blueprintable, BlueprintType)");
            code.AppendLine($"class ORBITBRIDGE_API {name} : public AOrbitManaged{surface.ActorBase}");
        }
        else
        {
            code.AppendLine("UCLASS(BlueprintType, Blueprintable, ClassGroup=(Orbit), meta=(BlueprintSpawnableComponent))");
            code.AppendLine($"class ORBITBRIDGE_API {name} : public UOrbitScriptComponent");
        }
        code.AppendLine("{");
        code.AppendLine("    GENERATED_BODY()");
        code.AppendLine("  public:");
        code.AppendLine($"    {name}(){ActorDefaultsEmitter.Initializer(type, surface)}");
        code.AppendLine("    {");
        code.AppendLine(surface.IsActor
            ? $"        SetScriptType(TEXT(\"{type.FullName}\"));"
            : $"        ScriptType = TEXT(\"{type.FullName}\");");
        foreach (var component in surface.Components)
        {
            code.AppendLine($"        this->{component.Name} = CreateDefaultSubobject<{component.NativeType}>(TEXT(\"{component.Name}\"));");
            if (component.IsScene)
            {
                string parent = component.Parent == null ? "GetRootComponent()" : $"this->{component.Parent}.Get()";
                code.AppendLine($"        this->{component.Name}->SetupAttachment({parent});");
            }
        }
        code.Append(ActorDefaultsEmitter.Generate(type, surface));
        code.Append(defaults);
        code.AppendLine("    }");
        if (surface.IsActor && preview != null)
        {
            code.AppendLine("#if WITH_EDITOR");
            code.AppendLine("    virtual void OnConstruction(const FTransform& Transform) override");
            code.AppendLine("    {");
            code.AppendLine("        Super::OnConstruction(Transform);");
            code.AppendLine($"        UOrbitScenePreview::BuildScenePreview(this, {preview});");
            code.AppendLine("    }");
            code.AppendLine("    virtual void BeginPlay() override");
            code.AppendLine("    {");
            code.AppendLine("        UOrbitScenePreview::ClearScenePreview(this);");
            code.AppendLine("        Super::BeginPlay();");
            code.AppendLine("    }");
            code.AppendLine("#endif");
        }
        foreach (var component in surface.Components)
        {
            code.AppendLine();
            code.AppendLine($"    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = \"Orbit|{type.Name}\")");
            code.AppendLine($"    TObjectPtr<{component.NativeType}> {component.Name};");
        }
        foreach (var (property, _) in surface.ActorClasses)
        {
            code.AppendLine();
            code.AppendLine($"    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = \"Orbit|{type.Name}\")");
            code.AppendLine($"    TSubclassOf<AActor> {property.Name};");
        }
        foreach (var field in surface.Properties)
        {
            string init = field.Default.Length == 0 ? "" : " = " + field.Default;
            code.AppendLine();
            code.AppendLine($"    UPROPERTY({PropertyOptions.Generate(field)}, Category = \"Orbit|{type.Name}\")");
            code.AppendLine($"    {field.NativeType} {field.Name}{init};");
        }
        for (int i = 0; i < surface.Functions.Count; i++)
        {
            var method = surface.Functions[i];
            var kind = ScriptSurface.KindOf(method);
            if (kind == FunctionKind.Delegate)
            {
                code.AppendLine();
                code.AppendLine($"    UPROPERTY(BlueprintAssignable, Category = \"Orbit|{type.Name}\")");
                code.AppendLine($"    {DelegateName(name, method)} {method.Name};");
                continue;
            }
            FunctionEmitter.EmitFunction(code, type.Name, method, i, kind);
        }
        if (surface.OverridesDamage)
        {
            code.AppendLine();
            code.AppendLine("    virtual float TakeDamage(float Amount, const FDamageEvent& Event, AController* InstigatorController, AActor* Causer) override");
            code.AppendLine("    {");
            code.AppendLine("        return DispatchManagedDamage(Amount, Event, InstigatorController, Causer);");
            code.AppendLine("    }");
        }
        EmitLiveBindings(code, surface);
        code.AppendLine();
        code.AppendLine("    virtual int32 ReadScriptValue(int32 Slot, uint64& Out) const override");
        code.AppendLine("    {");
        code.AppendLine("        switch (Slot)");
        code.AppendLine("        {");
        code.AppendLine($"        case -1: Out = 0x{surface.Schema:X16}ULL; return 0;");
        for (int i = 0; i < surface.Properties.Count; i++)
        {
            var field = surface.Properties[i];
            if (field.Buffered)
            {
                continue;
            }
            string read = field.NativeType switch
            {
                "int32" => $"Out = static_cast<uint32>({field.Name}); return 0;",
                "bool" => $"Out = {field.Name} ? 1 : 0; return 0;",
                "float" => $"Out = 0; FMemory::Memcpy(&Out, &{field.Name}, sizeof(float)); return 0;",
                "FOrbitComponentReference" => $"return ReadReference({field.Name}, Out);",
                _ => throw new InvalidDataException(field.NativeType)
            };
            code.AppendLine($"        case {i}: {read}");
        }
        // Append component slots after properties so their order never changes live field indices.
        for (int i = 0; i < surface.Components.Count; i++)
        {
            string member = surface.Components[i].Name;
            code.AppendLine($"        case {surface.Properties.Count + i}: return this->ReadDefaultComponent(this->{member}.Get(), Out);");
        }
        code.AppendLine("        default: return -2;");
        code.AppendLine("        }");
        code.AppendLine("    }");
        code.AppendLine("};");
    }

    private static void EmitLiveBindings(StringBuilder code, ScriptSurface surface)
    {
        var scalarSlots = surface.LiveSlots.Values.Where(i => !surface.Properties[i].Buffered).ToArray();
        if (scalarSlots.Length > 0)
        {
            code.AppendLine();
            code.AppendLine("    virtual int32 WriteScriptValue(int32 Slot, uint32 Bits) override");
            code.AppendLine("    {");
            code.AppendLine("        switch (Slot)");
            code.AppendLine("        {");
            foreach (int index in scalarSlots)
            {
                var field = surface.Properties[index];
                string write = field.NativeType == "bool" ? $"{field.Name} = Bits != 0;" :
                    $"FMemory::Memcpy(&{field.Name}, &Bits, sizeof(Bits));";
                code.AppendLine($"        case {index}: {write} return 0;");
            }
            code.AppendLine("        default: return -2;");
            code.AppendLine("        }");
            code.AppendLine("    }");
        }
        var bufferSlots = surface.LiveSlots.Values.Where(i => surface.Properties[i].Buffered).ToArray();
        if (bufferSlots.Length > 0)
        {
            code.AppendLine();
            code.AppendLine("    virtual int32 TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite) override");
            code.AppendLine("    {");
            code.AppendLine("        switch (Slot)");
            code.AppendLine("        {");
            foreach (int index in bufferSlots)
            {
                var field = surface.Properties[index];
                var type = field.Property.PropertyType;
                string method = "Transfer";
                string argument = $"this->{field.Name}";
                string reflected = $"FOrbitScriptBuffer::FindDeclaredProperty(StaticClass(), TEXT(\"{field.Name}\")), &{argument}";
                bool typed = ScriptSurface.UsesContainer(type);
                if (typed)
                {
                    method = "TransferContainer";
                    argument = reflected;
                }
                else if (field.Structure is { } structure)
                {
                    method = type.IsArray ? "TransferStructArray" : "TransferStruct";
                    argument = $"{structure.Type.Name}::StaticStruct(), &{argument}";
                }
                code.AppendLine($"        case {index}:");
                if (typed || type.IsArray || type == typeof(Dictionary<int, int>) || type == typeof(HashSet<int>))
                {
                    code.AppendLine($"            if (Kind == 15) return FOrbitScriptBuffer::TransferElement({reflected}, Data, Count, bWrite);");
                }
                if (field.Structure != null)
                {
                    code.AppendLine($"            if (Kind == 16) return FOrbitScriptBuffer::TransferNestedElement({reflected}, Data, Count, bWrite);");
                }
                code.AppendLine($"            return FOrbitScriptBuffer::{method}({argument}, Kind, Data, Count, bWrite);");
            }
            code.AppendLine("        default: return -2;");
            code.AppendLine("        }");
            code.AppendLine("    }");
        }
        var directEvents = surface.EventSlots.Values.Where(i => !ScriptSurface.UsesFrame(surface.Functions[i])).ToArray();
        if (directEvents.Length > 0)
        {
            code.AppendLine();
            code.AppendLine("    virtual int32 InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out) override");
            code.AppendLine("    {");
            code.AppendLine("        switch (Slot)");
            code.AppendLine("        {");
            foreach (int index in directEvents)
            {
                var method = surface.Functions[index];
                string argument = method.GetParameters().Length == 0 ? "" : "Argument";
                string prefix = method.ReturnType == typeof(void) ? "Out = 0; " : "Out = ";
                string call = ScriptSurface.KindOf(method) == FunctionKind.Delegate ? $"this->{method.Name}.Broadcast" : method.Name;
                code.AppendLine($"        case {index}: {prefix}{call}({argument}); return 0;");
            }
            code.AppendLine("        default: return -2;");
            code.AppendLine("        }");
            code.AppendLine("    }");
        }
        FunctionEmitter.EmitFrameEvents(code, surface);
    }
}
