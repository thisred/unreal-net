using System.Reflection;
using System.Runtime.Loader;
using System.Security.Cryptography;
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
            string? indexRoot = null;
            switch (args)
            {
                case ["--empty", var project]:
                    root = project;
                    types = [];
                    break;
                case ["--assembly" or "--previews", var file, var project, .. var modules]:
                    root = project;
                    if (args[0] == "--assembly" && modules is ["--index", var sourceRoot, .. var remaining])
                    {
                        indexRoot = sourceRoot;
                        modules = remaining;
                    }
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
                    throw new InvalidDataException("Expected --assembly or --previews <game.dll> <destination> [--index <source-root>] [module.dll ...], or --empty <project-root>.");
            }
            var scripts = SelectScripts(types);
            var editor = args[0] == "--assembly" ? new EditorSchema() : null;
            string layouts = BlueprintLayoutStamp(types);
            string output = Generate(scripts, editor) + layouts;
            if (editor != null)
            {
                WriteIfChanged(Path.Combine(root, "Intermediate/UnrealNet/EditorTypes.json"), editor.Serialize(scripts, layouts));
                if (indexRoot != null)
                    WriteIfChanged(Path.Combine(root, "Intermediate/UnrealNet/EditorIndex.json"), EditorIndex.Serialize(scripts, indexRoot));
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

    // Both the standalone header check and the editor's static hash must reject a
    // candidate built against different Blueprint records, even in a logic-only DLL.
    private static string BlueprintLayoutStamp(Type[] types)
    {
        var values = types.Where(t => t.IsValueType)
            .Select(t => t.GetCustomAttribute<NativeReferenceAttribute>())
            .Where(a => a?.Layout != null).Select(a => $"{a!.Descriptor}:{a.Layout}").Order(StringComparer.Ordinal);
        string text = string.Join("\n", values);
        return text.Length == 0 ? "" :
            $"\n// Orbit Blueprint layouts {Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(text)))}\n";
    }

    internal static Type[] SelectScripts(Type[] types)
    {
        var scripts = types.Where(t =>
            t.IsDefined(typeof(OrbitScriptAttribute), false) || t.IsAssignableTo(typeof(ActorScript)) ||
            t.IsDefined(typeof(UClassAttribute), false) || t.IsAssignableTo(typeof(AActor)) || t.IsAssignableTo(typeof(UObject)) ||
            t.IsAssignableTo(typeof(UActorComponent)) ||
            t.IsDefined(typeof(UEnumAttribute), false) || t.IsDefined(typeof(UStructAttribute), false) ||
            t.IsDefined(typeof(UInterfaceAttribute), false) ||
            t.IsDefined(typeof(FormerlySerializedAsAttribute), false)).ToArray();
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

    private static readonly HashSet<string> BoundObjectNames = typeof(UObject).Assembly.GetExportedTypes()
        .Where(type => type.IsClass && type.Name.StartsWith('U') && !type.IsSubclassOf(typeof(BlueprintProxy)))
        .Select(type => type.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);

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
        var objects = new List<Type>();
        var componentTypes = new List<Type>();
        Type? defaultPawn = null, defaultController = null;
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "OrbitManagedActor", "OrbitManagedOwner", "OrbitScriptComponent", "OrbitScriptSceneComponent", "OrbitComponentBinding",
            "OrbitManagedPawn", "OrbitManagedCharacter",
            "OrbitManagedPlayerController", "OrbitPlayerGameMode", "OrbitHUD", "OrbitScenePreview",
            "OrbitManagedObject", "OrbitObjectBinding", "OrbitWorldSubsystem", "OrbitBlueprintActor", "OrbitBlueprintCalls", "OrbitComponentReference",
            "OrbitBlueprintComponent", "OrbitBlueprintSceneComponent", "OrbitBlueprintObject", "OrbitBlueprintRootActor",
            "OrbitBlueprintPawn", "OrbitBlueprintCharacter", "OrbitBlueprintPlayerController", "OrbitBlueprintPlayerLayout",
            "Actor", "ActorComponent", "SceneComponent", "Pawn", "Character", "Controller", "PlayerController",
            "None", "Object", "Class", "Field", "Struct",
            "ScriptStruct", "Enum", "Function", "Interface", "Package", "World", "Engine", "GameInstance", "Subsystem"
        };
        names.UnionWith(typeof(AActor).Assembly.GetExportedTypes()
            .Where(t => t.IsSubclassOf(typeof(AActor)) && !t.IsGenericType).Select(t => t.Name[1..]));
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
            if (type.IsDefined(typeof(FormerlySerializedAsAttribute), false))
                throw new InvalidDataException($"[FormerlySerializedAs] requires a [UStruct] on {type.FullName}.");
            var surface = new ScriptSurface(type);
            if (surface.IsInterface) extraHeaders.Add("UObject/Interface.h");
            if (surface.Functions.Any(m => ScriptSurface.Hook(m)?.Kind == "Montage"))
                extraHeaders.Add("Animation/AnimMontage.h");
            if (type.IsDefined(typeof(BehaviorTaskAttribute), false))
            {
                extraHeaders.Add("AIController.h");
                extraHeaders.Add("BehaviorTree/BehaviorTreeComponent.h");
            }
            if (type.IsDefined(typeof(DelayedServerAbilityAttribute), false))
                extraHeaders.Add("Abilities/Tasks/AbilityTask_WaitDelay.h");
            if (surface.InterfaceReferences.Count != 0) extraHeaders.Add("UObject/ScriptInterface.h");
            if (surface.Properties.Any(p => p.Replicated)) extraHeaders.Add("Net/UnrealNetwork.h");
            foreach (Type value in surface.Properties.Select(p => p.Property.PropertyType)
                .Concat(surface.Functions.SelectMany(m => m.GetParameters().Append(m.ReturnParameter).Select(p => p.ParameterType))))
            {
                Type member = value.IsByRef ? value.GetElementType()! : value;
                if (ScriptSurface.PointerTarget(member) is not { } target || member.GetGenericTypeDefinition() == typeof(TSubclassOf<>))
                    continue;
                extraHeaders.Add("UObject/SoftObjectPtr.h");
                if (ScriptSurface.AssetHeader(target) is { } header) extraHeaders.Add(header);
            }
            string defaults = CharacterDefaultsEmitter.Generate(surface, extraHeaders);
            if ((surface.NativeObjectHeader ?? surface.NativeActorHeader) is { } nativeHeader) extraHeaders.Add(nativeHeader);
            foreach (var widget in surface.BoundWidgets) extraHeaders.Add(widget.Header);
            // These subsystem roots declare Within, so UHT-generated outer accessors need the owner type.
            if (type.BaseType == typeof(UGameInstanceSubsystem)) extraHeaders.Add("Engine/GameInstance.h");
            if (type.BaseType == typeof(ULocalPlayerSubsystem)) extraHeaders.Add("Engine/LocalPlayer.h");
            if (surface.Schema == 0)
            {
                continue;
            }
            string name = surface.IsUClass || surface.IsInterface ? type.Name : "UOrbit" + type.Name + "Component";
            // UE reflection drops the A or U prefix when registering class names.
            if (!names.Add(name[1..]) || ((surface.IsObject || surface.IsComponent) && BoundObjectNames.Contains(name)) ||
                (surface.IsInterface && BoundObjectNames.Contains("U" + name[1..])))
            {
                throw new InvalidDataException($"Duplicate generated UE class {name}.");
            }
            if (surface.IsObject)
            {
                objects.Add(type);
            }
            else if (surface.IsComponent)
            {
                componentTypes.Add(type);
            }
            else if (surface.IsActor)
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
            }
            editor?.Include(type, surface);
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
        // Compare the actual gameplay types. Matching only the UE name can bind a class
        // from a different namespace or assembly when exporting a subset of modules.
        var exportedClasses = entries.Where(entry => entry.Surface.IsUClass).Select(entry => entry.Type).ToHashSet();
        var exportedInterfaces = entries.Where(entry => entry.Surface.IsInterface).Select(entry => entry.Type).ToHashSet();
        foreach (var entry in entries)
        {
            foreach (var modifier in entry.Type.GetCustomAttributes<GameplayModifierAttribute>(false))
                if (!exportedClasses.Contains(modifier.Set))
                    throw new InvalidDataException($"Attribute set {modifier.Set.FullName} is not included in this export.");
            foreach (var contract in entry.Surface.InterfaceReferences)
                if (!exportedInterfaces.Contains(contract))
                    throw new InvalidDataException($"Interface {contract.FullName} on {entry.Type.FullName} is not included in this export.");
            if (entry.Surface.ManagedBase is { } parent)
            {
                if (!exportedClasses.Contains(parent))
                    throw new InvalidDataException($"Managed {ClassKind(parent)} base {parent.FullName} of {entry.Type.FullName} is not included in this export.");
            }
            foreach (var component in entry.Surface.Components)
            {
                if (!component.IsManaged) continue;
                Type target = component.Property.PropertyType;
                if (!exportedClasses.Contains(target))
                    throw new InvalidDataException($"Managed component {target.FullName} on {entry.Type.FullName}.{component.Name} is not included in this export.");
            }
        }
        if (objects.Count != 0) code.AppendLine("#include \"OrbitManagedObject.h\"");
        if (actors.Any(previews.ContainsKey)) code.AppendLine("#include \"OrbitScenePreview.h\"");
        code.AppendLine("#include \"GameFramework/GameModeBase.h\"");
        extraHeaders.Remove("GameFramework/GameModeBase.h");
        code.AppendLine("#include \"OrbitHUD.h\"");
        var ordered = ScriptSurface.OrderedStructures(structs.Values);
        var fastArrays = entries.SelectMany(e => e.Surface.Properties.Skip(e.Surface.InheritedPropertyCount))
            .Where(p => p.FastArrayKey != null).ToArray();
        if (fastArrays.Length > 0) extraHeaders.Add("Net/Serialization/FastArraySerializer.h");
        if (ordered.Any(row => row.IsTableRow)) extraHeaders.Add("Engine/DataTable.h");
        static bool UsesGameplayTag(Type type) => type == typeof(FGameplayTag) ||
            type.HasElementType && UsesGameplayTag(type.GetElementType()!) ||
            type.IsGenericType && type.GetGenericArguments().Contains(typeof(FGameplayTag));
        if (ordered.SelectMany(s => s.Fields).Any(f => f.Type.Split('<', ',', '>').Contains(nameof(FGameplayTag))) ||
            entries.Any(e => e.Surface.Properties.Any(p => UsesGameplayTag(p.Property.PropertyType)) ||
                e.Surface.Functions.Any(m => UsesGameplayTag(m.ReturnType) || m.GetParameters().Any(p => UsesGameplayTag(p.ParameterType)))))
            extraHeaders.Add("GameplayTagContainer.h");
        var references = entries.SelectMany(entry => entry.Surface.ObjectReferences)
            .Concat(ordered.SelectMany(s => s.Fields).Select(f => f.ManagedObjectType).OfType<Type>()).ToHashSet();
        // Keep native UObject parent declarations in the shipping header without treating
        // inheritance as an incoming typed reference in the editor.
        references.UnionWith(entries.Where(e => e.Surface.IsObject).Select(e => e.Surface.ManagedBase).OfType<Type>());
        if (references.Count != 0 || entries.Any(entry => entry.Surface.Functions.Any(FunctionEmitter.UsesContainers) ||
            entry.Surface.Properties.Any(p => p.Structure != null || p.InterfaceType != null || ScriptSurface.UsesContainer(p.Property.PropertyType))))
        {
            code.AppendLine("#include \"UObject/UnrealType.h\"");
        }
        // Only roots actually selected by the project add UBT dependencies.
        foreach (var module in entries.Select(e => e.Surface.NativeBaseModule).OfType<string>().Distinct().Order(StringComparer.Ordinal))
            code.AppendLine($"// OrbitBaseModule {module}");
        foreach (var plugin in entries.Select(e => e.Surface.NativeBasePlugin).OfType<string>().Distinct().Order(StringComparer.Ordinal))
            code.AppendLine($"// OrbitBasePlugin {plugin}");
        foreach (string header in entries.SelectMany(e => e.Surface.Components).Select(c => c.Header).OfType<string>().Concat(extraHeaders)
            .Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal))
        {
            code.AppendLine($"#include \"{header}\"");
        }
        code.AppendLine("#include \"OrbitScriptTypes.generated.h\"");
        if (componentTypes.Count != 0) code.AppendLine("#define ORBIT_HAS_MANAGED_COMPONENTS 1");
        if (references.Count != 0)
        {
            code.AppendLine();
            foreach (var target in references.OrderBy(type => type.Name, StringComparer.Ordinal))
            {
                if (!exportedClasses.Contains(target))
                    throw new InvalidDataException($"Referenced managed {ClassKind(target)} {target.FullName} is not included in this export.");
                code.AppendLine($"class {target.Name};");
            }
        }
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
        foreach (var field in fastArrays) EmitFastArray(code, field, names);
        // An editor asset keeps the original UE name even when its C# declaration changes.
        // Reserve aliases only after all current names so swaps and rename chains cannot overlap.
        foreach (var structure in ordered)
            if (structure.FormerName is { } old && !names.Add(old[1..]))
                throw new InvalidDataException($"Conflicting former struct name '{old}' on {structure.Type.FullName}.");
        foreach (var contract in entries.Where(e => e.Surface.IsInterface && e.Surface.InterfaceReferences.Count != 0))
            foreach (var pin in contract.Surface.InterfaceReferences.OrderBy(t => t.FullName, StringComparer.Ordinal))
                code.AppendLine($"class {pin.Name};");
        foreach (var contract in entries.Where(e => e.Surface.IsInterface).OrderBy(e => e.Type.GetInterfaces().Length))
            FunctionEmitter.EmitInterface(code, contract.Type, contract.Surface);
        // Default subobjects and the classes assigned by a GameMode constructor
        // need complete definitions. Keep managed parents before their children.
        foreach (var (type, name, surface, defaults) in entries.Where(e => !e.Surface.IsInterface)
            .OrderByDescending(entry => entry.Type.IsDefined(typeof(GameplayAttributeAttribute), false))
            .ThenByDescending(entry => entry.Surface.IsComponent)
            .ThenBy(entry => entry.Surface.IsGameMode)
            .ThenBy(entry => InheritanceDepth(entry.Surface.ManagedBase)))
        {
            foreach (var method in surface.Functions.Skip(surface.InheritedFunctionCount)
                .Where(m => ScriptSurface.KindOf(m) == FunctionKind.Delegate))
            {
                string signature = DelegateName(name, method);
                string reflected = signature[1..] + "__DelegateSignature";
                if (reflected.Length > 1023)
                    throw new InvalidDataException($"Generated UE delegate name is too long: {signature}.");
                if (!names.Add(reflected) || structs.Values.Any(s => s.Type.Name == signature))
                {
                    throw new InvalidDataException($"Duplicate generated UE delegate {signature}.");
                }
                code.AppendLine();
                FunctionEmitter.EmitDelegate(code, method, signature);
            }
            Emit(code, type, name, surface, PreviewExport.Arguments(previews.GetValueOrDefault(type)), defaults,
                (defaultPawn, defaultController));
            if (report)
            {
                string components = surface.Components.Count == 0 ? "" : $" | {surface.Components.Count} default components";
                Console.WriteLine($"{type.FullName} {surface.Schema:X16} | {surface.Properties.Count} properties | {surface.Functions.Count} functions{components}");
            }
        }
        // Component declarations precede actors, which may create these exact components.
        // Resolve the owner only after both classes are complete.
        foreach (var entry in entries.Where(e => e.Surface.RequiredOwner != null).OrderBy(e => e.Type.Name, StringComparer.Ordinal))
            code.AppendLine($"inline const UClass* {entry.Type.Name}::OrbitRequiredOwner() const {{ return {entry.Surface.RequiredOwner!.Name}::StaticClass(); }}");
        // A project may select its first player class after the editor has already started.
        EmitPlayerGameMode(code, defaultPawn, defaultController);
        EmitClassLookup(code, "Actor", actors);
        EmitClassLookup(code, "Object", objects.Where(type => !type.IsAbstract));
        if (componentTypes.Count != 0)
            EmitClassLookup(code, "Component", componentTypes.Where(type => !type.IsAbstract));
        // Reflected properties and function pins can target abstract classes even when factories cannot create them.
        code.AppendLine();
        code.AppendLine("#define ORBIT_HAS_MANAGED_REFERENCE_CLASSES 1");
        EmitClassLookup(code, "Reference", objects.Concat(componentTypes).Where(type => type.IsAbstract),
            componentTypes.Count == 0 ? ["Actor", "Object"] : ["Actor", "Object", "Component"]);
        return code.ToString().ReplaceLineEndings("\n");
    }

    private static string ClassKind(Type type) => type.IsAssignableTo(typeof(AActor)) ? "Actor" :
        type.IsAssignableTo(typeof(UActorComponent)) ? "component" : "UObject";

    private static int InheritanceDepth(Type? parent)
    {
        int depth = 0;
        for (; parent != null && parent.IsDefined(typeof(UClassAttribute), false); parent = parent.BaseType) depth++;
        return depth;
    }

    private static void EmitClassLookup(StringBuilder code, string kind, IEnumerable<Type> classes, params string[] fallbacks)
    {
        code.AppendLine();
        code.AppendLine($"inline UClass* OrbitFindManaged{kind}Class(const FString& ManagedType)");
        code.AppendLine("{");
        foreach (var type in classes)
        {
            code.AppendLine($"    if (ManagedType.Equals(TEXT(\"{type.FullName}\"), ESearchCase::CaseSensitive))");
            code.AppendLine($"        return {type.Name}::StaticClass();");
        }
        foreach (string fallback in fallbacks)
            code.AppendLine($"    if (UClass* Found = OrbitFindManaged{fallback}Class(ManagedType)) return Found;");
        code.AppendLine("    return nullptr;");
        code.AppendLine("}");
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
        EmitPlayerClasses(code, pawn, controller);
        code.AppendLine("    }");
        EmitPlayerInit(code, pawn, controller);
        code.AppendLine("};");
    }

    private static void EmitPlayerClasses(StringBuilder code, Type? pawn, Type? controller)
    {
        code.AppendLine("        HUDClass = AOrbitHUD::StaticClass();");
        if (pawn != null)
        {
            code.AppendLine($"        DefaultPawnClass = {pawn.Name}::StaticClass();");
        }
        if (controller != null)
        {
            code.AppendLine($"        PlayerControllerClass = {controller.Name}::StaticClass();");
        }
    }

    private static void EmitPlayerInit(StringBuilder code, Type? pawn, Type? controller, ScriptSurface? surface = null)
    {
        string Argument(string name) => surface == null ? name : BindingArgument(surface, name);
        string map = Argument("MapName"), options = Argument("Options"), error = Argument("ErrorMessage");
        code.AppendLine($"    virtual void InitGame(const FString& {map}, const FString& {options}, FString& {error}) override");
        code.AppendLine("    {");
        code.AppendLine($"        OrbitNative::ConfigurePlayerDefaults(*this, TEXT(\"{pawn?.FullName}\"), TEXT(\"{controller?.FullName}\"), {error});");
        code.AppendLine($"        Super::InitGame({map}, {options}, {error});");
        code.AppendLine("    }");
    }

    private static string DelegateName(string owner, MethodInfo method)
    {
        return $"FOrbit{owner[1..]}_{method.Name}";
    }

    private static string FastArrayName(ScriptProperty field) => $"FOrbitDelta_{field.Property.DeclaringType!.Name}_{field.Name}";

    private static void EmitFastArray(StringBuilder code, ScriptProperty field, HashSet<string> names)
    {
        string name = FastArrayName(field);
        string item = name + "_Item";
        if (!names.Add(name[1..]) || !names.Add(item[1..]))
            throw new InvalidDataException($"Duplicate FastArray name {name}.");
        code.AppendLine($$"""

            USTRUCT()
            struct {{item}} : public FFastArraySerializerItem
            {
                GENERATED_BODY()
                UPROPERTY()
                {{field.Structure!.Type.Name}} Value;
            };

            USTRUCT()
            struct {{name}} : public FFastArraySerializer
            {
                GENERATED_BODY()
                UPROPERTY()
                TArray<{{item}}> Items;
                bool NetDeltaSerialize(FNetDeltaSerializeInfo& Info)
                {
                    return FFastArraySerializer::FastArrayDeltaSerialize<{{item}}, {{name}}>(Items, Info, *this);
                }
            };

            template<> struct TStructOpsTypeTraits<{{name}}> : TStructOpsTypeTraitsBase2<{{name}}>
            {
                enum { WithNetDeltaSerializer = true };
            };
            """);
    }

    private static void EmitStruct(StringBuilder code, ScriptStruct structure)
    {
        code.AppendLine();
        code.AppendLine("USTRUCT(BlueprintType)");
        string parent = structure.IsTableRow ? " : public FTableRowBase" : "";
        code.AppendLine($"struct ORBITBRIDGE_API {structure.Type.Name}{parent}");
        code.AppendLine("{");
        code.AppendLine("    GENERATED_BODY()");
        foreach (var field in structure.Fields)
        {
            string init = field.Type switch
            {
                "int32" => " = 0",
                "float" => " = 0.0f",
                "bool" => " = false",
                _ when ScriptSurface.NativeDefault(field.Type) is { } value => " = " + value,
                _ when field.Type.StartsWith("TObjectPtr<", StringComparison.Ordinal) => " = nullptr",
                _ when field.Enumeration is { } e && e.Type.Name == field.Type => $" = {e.Type.Name}::{e.Entries[0].Name}",
                _ => ""
            };
            code.AppendLine();
            code.AppendLine($"    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = \"Orbit|{structure.Type.Name}\")");
            code.AppendLine($"    {field.Type} {field.Name}{init};");
        }
        code.AppendLine("};");
    }

    private static void Emit(StringBuilder code, Type type, string name, ScriptSurface surface, string? preview,
        string defaults, (Type? Pawn, Type? Controller) players)
    {
        string interfaces = string.Concat(surface.DeclaredInterfaces.Select(contract => $", public {contract.Name}"));
        code.AppendLine();
        if (surface.IsObject || surface.IsActor)
        {
            // A Blueprint cannot supply the managed instance of an abstract C# class.
            // Subsystems also have a unique native identity in their owner's UE collection.
            string options = type.IsAbstract ? "Abstract, NotBlueprintable, BlueprintType" :
                type.IsAssignableTo(typeof(USubsystem)) ? "NotBlueprintable, BlueprintType" : "Blueprintable, BlueprintType";
            if (surface.BoundComponents.Count != 0)
            {
                string requirements = string.Join("|", surface.BoundComponents.Select(component => component.Metadata));
                options += $", meta=(OrbitBoundComponents=\"{requirements}\")";
            }
            code.AppendLine($"UCLASS({options})");
            var parent = surface.ManagedBase?.Name ?? (surface.NativeActorHeader != null
                ? $"{type.BaseType!.Name}, public IOrbitManagedOwner"
                : surface.NativeObjectHeader != null ? $"{type.BaseType!.Name}, public IOrbitObjectBinding"
                : surface.IsObject ? "UOrbitManagedObject" : $"AOrbitManaged{surface.ActorBase}");
            code.AppendLine($"class ORBITBRIDGE_API {name} : public {parent}{interfaces}");
        }
        else if (surface.IsComponent)
        {
            code.AppendLine(type.IsAbstract
                ? "UCLASS(Abstract, NotBlueprintable, BlueprintType, ClassGroup=(Orbit), meta=(OrbitManagedComponent=\"true\"))"
                : "UCLASS(BlueprintType, Blueprintable, ClassGroup=(Orbit), meta=(OrbitManagedComponent=\"true\", BlueprintSpawnableComponent))");
            string parent = surface.ManagedBase?.Name ?? (surface.IsSceneComponent ? "UOrbitScriptSceneComponent" : "UOrbitScriptComponent");
            code.AppendLine($"class ORBITBRIDGE_API {name} : public {parent}{interfaces}");
        }
        else
        {
            code.AppendLine("UCLASS(BlueprintType, Blueprintable, ClassGroup=(Orbit), meta=(BlueprintSpawnableComponent))");
            code.AppendLine($"class ORBITBRIDGE_API {name} : public UOrbitScriptComponent");
        }
        code.AppendLine("{");
        code.AppendLine("    GENERATED_BODY()");
        code.AppendLine("  public:");
        if (surface.IsObject)
        {
            foreach (var attribute in type.GetCustomAttributes<GameplayAttributeAttribute>(false).OrderBy(a => a.Name, StringComparer.Ordinal))
            {
                code.AppendLine("    UPROPERTY(BlueprintReadOnly, Category = \"Orbit|Attributes\")");
                code.AppendLine(FormattableString.Invariant($"    FGameplayAttributeData {attribute.Name} = FGameplayAttributeData(static_cast<float>({attribute.Initial:R}));"));
            }
            if (type.BaseType == typeof(UAnimNotifyState))
            {
                code.AppendLine("    virtual UWorld* GetWorld() const override { return OrbitNotifyWorld; }");
                code.AppendLine("  protected:");
                code.AppendLine("    UWorld* OrbitNotifyWorld = nullptr;");
                code.AppendLine("  public:");
            }
            if (type.GetCustomAttribute<BehaviorTaskAttribute>(false) is { } task)
            {
                code.AppendLine($"    {name}(const FObjectInitializer& Init) : Super(Init) {{ bCreateNodeInstance = true; }}");
                code.AppendLine("    virtual EBTNodeResult::Type ExecuteTask(UBehaviorTreeComponent& OrbitTree, uint8*) override");
                code.AppendLine("    {");
                code.AppendLine("        auto* OrbitController = OrbitTree.GetAIOwner();");
                code.AppendLine("        APawn* OrbitPawn = OrbitController ? OrbitController->GetPawn() : nullptr;");
                code.AppendLine($"        return OrbitPawn && this->{task.Method}(OrbitPawn) ? EBTNodeResult::Succeeded : EBTNodeResult::Failed;");
                code.AppendLine("    }");
            }
            var delay = type.GetCustomAttribute<DelayedServerAbilityAttribute>(false);
            if (type.IsDefined(typeof(InstantServerAbilityAttribute), false) || delay != null)
            {
                code.AppendLine($"    {name}(const FObjectInitializer& Init) : Super(Init)");
                code.AppendLine("    {");
                code.AppendLine("        InstancingPolicy = EGameplayAbilityInstancingPolicy::InstancedPerActor;");
                code.AppendLine("        NetExecutionPolicy = EGameplayAbilityNetExecutionPolicy::ServerOnly;");
                code.AppendLine("    }");
                code.AppendLine("    virtual void ActivateAbility(FGameplayAbilitySpecHandle Handle, const FGameplayAbilityActorInfo* Info,");
                code.AppendLine("        FGameplayAbilityActivationInfo Activation, const FGameplayEventData* Event) override");
                code.AppendLine("    {");
                code.AppendLine("        const bool bCommitted = CommitAbility(Handle, Info, Activation);");
                if (delay == null)
                    code.AppendLine("        if (bCommitted && IsActive()) K2_ActivateAbility();");
                else
                {
                    code.AppendLine("        if (bCommitted && IsActive())");
                    code.AppendLine("        {");
                    code.AppendLine(FormattableString.Invariant($"            if (auto* OrbitDelay = UAbilityTask_WaitDelay::WaitDelay(this, static_cast<float>({delay.Seconds:R})))"));
                    code.AppendLine("            {");
                    code.AppendLine($"                OrbitDelay->OnFinish.AddDynamic(this, &{name}::OrbitAbilityTaskFinished);");
                    code.AppendLine("                OrbitDelay->ReadyForActivation();");
                    code.AppendLine("                return;");
                    code.AppendLine("            }");
                    code.AppendLine("        }");
                }
                code.AppendLine("        if (IsActive()) EndAbility(Handle, Info, Activation, true, !bCommitted);");
                code.AppendLine("    }");
                if (delay != null)
                {
                    code.AppendLine("    UFUNCTION()");
                    code.AppendLine("    void OrbitAbilityTaskFinished()");
                    code.AppendLine("    {");
                    code.AppendLine("        if (IsActive()) K2_ActivateAbility();");
                    code.AppendLine("        if (IsActive()) K2_EndAbility();");
                    code.AppendLine("    }");
                }
            }
            if (type.GetCustomAttribute<TimedGameplayEffectAttribute>() is { } timed)
            {
                code.AppendLine($"    {name}(const FObjectInitializer& Init) : Super(Init)");
                code.AppendLine("    {");
                code.AppendLine("        DurationPolicy = EGameplayEffectDurationType::HasDuration;");
                code.AppendLine(FormattableString.Invariant($"        DurationMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(static_cast<float>({timed.Seconds:R})));"));
                foreach (var modifier in type.GetCustomAttributes<GameplayModifierAttribute>(false))
                {
                    code.AppendLine("        {");
                    code.AppendLine("            FGameplayModifierInfo& OrbitMod = Modifiers.AddDefaulted_GetRef();");
                    code.AppendLine($"            OrbitMod.Attribute = FGameplayAttribute(FindFProperty<FStructProperty>({modifier.Set.Name}::StaticClass(), TEXT(\"{modifier.Name}\")));");
                    code.AppendLine("            OrbitMod.ModifierOp = EGameplayModOp::Additive;");
                    code.AppendLine(FormattableString.Invariant($"            OrbitMod.ModifierMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(static_cast<float>({modifier.Amount:R})));"));
                    code.AppendLine("        }");
                }
                code.AppendLine("    }");
            }
            if (type.BaseType == typeof(UWorldSubsystem))
            {
                // The stock UE policy also creates instances in non-game editor worlds.
                code.AppendLine("    virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override");
                code.AppendLine("    {");
                code.AppendLine("        return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;");
                code.AppendLine("    }");
            }
            code.AppendLine($"    virtual const TCHAR* OrbitManagedType() const override {{ return TEXT(\"{type.FullName}\"); }}");
        }
        else
        {
            if (surface.IsComponent)
                code.AppendLine($"    virtual const TCHAR* OrbitComponentType() const override {{ return TEXT(\"{type.FullName}\"); }}");
            if (surface.RequiredOwner != null)
                code.AppendLine("    virtual const UClass* OrbitRequiredOwner() const override;");
            EmitActorInitialization(code, type, name, surface, preview, defaults, players);
        }
        EmitMembers(code, type, name, surface);
    }

    private static void EmitActorInitialization(StringBuilder code, Type type, string name, ScriptSurface surface,
        string? preview, string defaults, (Type? Pawn, Type? Controller) players)
    {
        code.AppendLine($"    {name}(){ActorDefaultsEmitter.Initializer(type, surface)}");
        code.AppendLine("    {");
        if (surface.NativeActorHeader != null)
            code.AppendLine("        ScriptBridge = IOrbitManagedOwner::CreateOrbitScriptBridge(*this, NAME_None);");
        code.AppendLine(surface.IsActor
            ? $"        SetScriptType(TEXT(\"{type.FullName}\"));"
            : $"        ScriptType = TEXT(\"{type.FullName}\");");
        bool modeRoot = surface.IsGameMode && surface.ManagedBase == null;
        if (modeRoot)
            EmitPlayerClasses(code, players.Pawn, players.Controller);
        if (surface.GameState is { } gameState)
            code.AppendLine($"        GameStateClass = {gameState.Name}::StaticClass();");
        if (surface.PlayerState is { } playerState)
            code.AppendLine($"        PlayerStateClass = {playerState.Name}::StaticClass();");
        if (surface.DeclaresNetworking)
        {
            code.AppendLine(surface.IsComponent ? "        SetIsReplicatedByDefault(true);" : "        bReplicates = true;");
            code.AppendLine("        bReplicateUsingRegisteredSubObjectList = true;");
        }
        foreach (var component in surface.Components.Where(c => c.Property.DeclaringType == type))
        {
            code.AppendLine($"        this->{component.Name} = CreateDefaultSubobject<{component.NativeType}>(TEXT(\"{component.Name}\"));");
            if (component.IsRoot)
                code.AppendLine($"        AActor::SetRootComponent(this->{component.Name}.Get());");
            else if (component.IsScene)
            {
                string parent = component.Parent == null ? "GetRootComponent()" : $"this->{component.Parent}.Get()";
                code.AppendLine($"        this->{component.Name}->SetupAttachment({parent});");
            }
        }
        code.Append(ActorDefaultsEmitter.Generate(type, surface));
        code.Append(defaults);
        code.AppendLine("    }");
        if (modeRoot)
            EmitPlayerInit(code, players.Pawn, players.Controller, surface);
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
        foreach (var component in surface.Components.Where(c => c.Property.DeclaringType == type))
        {
            code.AppendLine();
            code.AppendLine($"    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = \"Orbit|{type.Name}\")");
            code.AppendLine($"    TObjectPtr<{component.NativeType}> {component.Name};");
        }
        foreach (var (property, _) in surface.ActorClasses)
        {
            if (property.DeclaringType != type) continue;
            code.AppendLine();
            code.AppendLine($"    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = \"Orbit|{type.Name}\")");
            code.AppendLine($"    TSubclassOf<AActor> {property.Name};");
        }
    }

    private static void EmitMembers(StringBuilder code, Type type, string name, ScriptSurface surface)
    {
        foreach (var widget in surface.BoundWidgets.Where(w => w.Property.DeclaringType == type))
        {
            code.AppendLine();
            code.AppendLine(widget.Optional ? "    UPROPERTY(meta=(BindWidgetOptional))" : "    UPROPERTY(meta=(BindWidget))");
            code.AppendLine($"    TObjectPtr<{widget.Property.PropertyType.Name}> {widget.Property.Name};");
        }
        foreach (var field in surface.Properties.Skip(surface.InheritedPropertyCount))
        {
            string init = field.Default.Length == 0 ? "" : " = " + field.Default;
            code.AppendLine();
            if (field.FastArrayKey != null)
            {
                code.AppendLine("    UPROPERTY(Replicated, Transient)");
                code.AppendLine($"    {FastArrayName(field)} {field.Name};");
                continue;
            }
            string category = field.Metadata?.Category ?? $"Orbit|{type.Name}";
            string notify = surface.IsViewModel ? "FieldNotify, " : "";
            code.AppendLine($"    UPROPERTY({notify}{PropertyOptions.Generate(field)}, Category = \"{category}\")");
            code.AppendLine($"    {field.NativeType} {field.Name}{init};");
        }
        var replicated = surface.Properties.Skip(surface.InheritedPropertyCount).Where(p => p.Replicated).ToArray();
        if (replicated.Length != 0)
        {
            code.AppendLine();
            if (surface.IsObject)
                code.AppendLine("    virtual bool IsSupportedForNetworking() const override { return true; }");
            code.AppendLine("    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override");
            code.AppendLine("    {");
            code.AppendLine("        Super::GetLifetimeReplicatedProps(OutLifetimeProps);");
            foreach (var field in replicated)
                code.AppendLine(field.Condition == LifetimeCondition.None
                    ? $"        DOREPLIFETIME({name}, {field.Name});"
                    : $"        DOREPLIFETIME_CONDITION({name}, {field.Name}, COND_{field.Condition});");
            code.AppendLine("    }");
        }
        for (int i = surface.InheritedFunctionCount; i < surface.Functions.Count; i++)
        {
            var method = surface.Functions[i];
            if (ScriptSurface.Hook(method) != null) continue;
            var kind = ScriptSurface.KindOf(method);
            if (kind == FunctionKind.Delegate)
            {
                code.AppendLine();
                code.AppendLine($"    UPROPERTY(BlueprintAssignable, Category = \"Orbit|{type.Name}\")");
                code.AppendLine($"    {DelegateName(name, method)} {method.Name};");
                continue;
            }
            FunctionEmitter.EmitFunction(code, type.Name, method, i, kind,
                replicated.Any(field => field.ReplicatedUsing == method.Name), surface.InterfaceMethods.GetValueOrDefault(method.Name));
        }
        FunctionEmitter.EmitEngineOverrides(code, type.Name, surface);
        if (surface.OverridesDamage)
        {
            string amount = BindingArgument(surface, "Amount");
            string damageEvent = BindingArgument(surface, "Event");
            string controller = BindingArgument(surface, "InstigatorController");
            string causer = BindingArgument(surface, "Causer");
            code.AppendLine();
            code.AppendLine($"    virtual float TakeDamage(float {amount}, const FDamageEvent& {damageEvent}, AController* {controller}, AActor* {causer}) override");
            code.AppendLine("    {");
            code.AppendLine($"        return DispatchManagedDamage({amount}, {damageEvent}, {controller}, {causer});");
            code.AppendLine("    }");
        }
        EmitLiveBindings(code, surface);
        string slot = BindingArgument(surface, "Slot");
        string result = BindingArgument(surface, "Out");
        code.AppendLine();
        code.AppendLine($"    virtual int32 ReadScriptValue(int32 {slot}, uint64& {result}) const override");
        code.AppendLine("    {");
        code.AppendLine($"        switch ({slot})");
        code.AppendLine("        {");
        code.AppendLine($"        case -1: {result} = 0x{surface.Schema:X16}ULL; return 0;");
        for (int i = surface.InheritedPropertyCount; i < surface.Properties.Count; i++)
        {
            var field = surface.Properties[i];
            if (field.Buffered)
            {
                // A new buffered field can occupy an old component slot. Never
                // fall through to the parent's scalar reader for that index.
                if (i - surface.InheritedPropertyCount < surface.InheritedComponentCount)
                    code.AppendLine($"        case {i}: return -2;");
                continue;
            }
            string access = surface.IsObject ? $"this->{field.Name}" : field.Name;
            string read = field.NativeType switch
            {
                "int32" => $"{result} = static_cast<uint32>({access}); return 0;",
                "bool" => $"{result} = {access} ? 1 : 0; return 0;",
                "float" => $"{result} = 0; FMemory::Memcpy(&{result}, &{access}, sizeof(float)); return 0;",
                "double" => $"FMemory::Memcpy(&{result}, &{access}, sizeof(double)); return 0;",
                "FOrbitComponentReference" => $"return ReadReference({access}, {result});",
                _ => throw new InvalidDataException(field.NativeType)
            };
            code.AppendLine($"        case {i}: {read}");
        }
        // Component slots follow the full property list, so inherited components
        // get new read slots when the derived class appends properties.
        for (int i = 0; i < surface.Components.Count; i++)
        {
            string member = surface.Components[i].Name;
            code.AppendLine($"        case {surface.Properties.Count + i}: return this->ReadDefaultComponent(this->{member}.Get(), {result});");
        }
        EmitFallback(code, surface, $"ReadScriptValue({slot}, {result})");
        code.AppendLine("        }");
        code.AppendLine("    }");
        if (surface.NativeActorHeader != null)
            EmitNativeActorBridge(code, surface);
        code.AppendLine("};");
    }

    // The first managed class above a native UE base owns one bridge. Its descendants
    // inherit that bridge and use the same qualified UE damage fallback.
    private static void EmitNativeActorBridge(StringBuilder code, ScriptSurface surface)
    {
        string amount = BindingArgument(surface, "Amount");
        string damageEvent = BindingArgument(surface, "Event");
        string controller = BindingArgument(surface, "InstigatorController");
        string causer = BindingArgument(surface, "Causer");
        code.AppendLine();
        code.AppendLine("  private:");
        code.AppendLine("    UPROPERTY()");
        code.AppendLine("    TObjectPtr<UOrbitScriptComponent> ScriptBridge;");
        code.AppendLine("    virtual UOrbitScriptComponent* GetOrbitScriptBridge() const override final { return ScriptBridge.Get(); }");
        code.AppendLine($"    virtual float InvokeOrbitParentDamage(float {amount}, const FDamageEvent& {damageEvent}, AController* {controller}, AActor* {causer}) override final");
        code.AppendLine("    {");
        code.AppendLine($"        return Super::TakeDamage({amount}, {damageEvent}, {controller}, {causer});");
        code.AppendLine("    }");
    }

    // Inherited slots are a stable prefix. Resolve them in the declaring class so
    // FindDeclaredProperty and event container lookups use the correct StaticClass().
    internal static void EmitFallback(StringBuilder code, ScriptSurface surface, string call)
    {
        code.AppendLine(surface.ManagedBase == null ? "        default: return -2;" : $"        default: return Super::{call};");
    }

    // UE treats shadowing a member as a build error. Keep common property names such as Count and Data usable.
    private static string BindingArgument(ScriptSurface surface, string name)
    {
        while ((surface.IsWidget && name == "Slot") ||
            surface.Properties.Any(property => property.Name == name) ||
            surface.BoundWidgets.Any(widget => widget.Property.Name == name) ||
            surface.Functions.Any(function => function.Name == name) ||
            surface.Components.Any(component => component.Name == name) ||
            surface.ActorClasses.Any(selection => selection.Property.Name == name))
            name = "In" + name;
        return name;
    }

    private static void EmitLiveBindings(StringBuilder code, ScriptSurface surface)
    {
        string slot = BindingArgument(surface, "Slot");
        var ownSlots = surface.LiveSlots.Values.Where(i => i >= surface.InheritedPropertyCount);
        var scalarSlots = ownSlots.Where(i => !surface.Properties[i].Buffered).ToArray();
        if (scalarSlots.Length > 0)
        {
            string bits = BindingArgument(surface, "Bits");
            code.AppendLine();
            code.AppendLine($"    virtual int32 WriteScriptValue(int32 {slot}, uint32 {bits}) override");
            code.AppendLine("    {");
            code.AppendLine($"        switch ({slot})");
            code.AppendLine("        {");
            foreach (int index in scalarSlots)
            {
                var field = surface.Properties[index];
                string access = surface.IsObject ? $"this->{field.Name}" : field.Name;
                string write = field.NativeType == "bool" ? $"{access} = {bits} != 0;" :
                    $"FMemory::Memcpy(&{access}, &{bits}, sizeof({bits}));";
                if (surface.IsViewModel)
                {
                    string decode = field.NativeType == "bool" ? $"const bool OrbitNext = {bits} != 0;" :
                        $"{field.NativeType} OrbitNext; FMemory::Memcpy(&OrbitNext, &{bits}, sizeof({bits}));";
                    code.AppendLine($"        case {index}: {{ {decode} UE_MVVM_SET_PROPERTY_VALUE({field.Name}, OrbitNext); return 0; }}");
                }
                else code.AppendLine($"        case {index}: {write} return 0;");
            }
            EmitFallback(code, surface, $"WriteScriptValue({slot}, {bits})");
            code.AppendLine("        }");
            code.AppendLine("    }");
        }
        var bufferSlots = ownSlots.Where(i => surface.Properties[i].Buffered).ToArray();
        if (bufferSlots.Length > 0)
        {
            string kind = BindingArgument(surface, "Kind");
            string data = BindingArgument(surface, "Data");
            string count = BindingArgument(surface, "Count");
            string write = BindingArgument(surface, "bWrite");
            string buffer = $"{data}, {count}, {write}";
            code.AppendLine();
            code.AppendLine($"    virtual int32 TransferScriptValue(int32 {slot}, int32 {kind}, void* {data}, int32 {count}, bool {write}) override");
            code.AppendLine("    {");
            code.AppendLine($"        switch ({slot})");
            code.AppendLine("        {");
            foreach (int index in bufferSlots)
            {
                var field = surface.Properties[index];
                var type = field.Property.PropertyType;
                string method = "Transfer";
                string argument = $"this->{field.Name}";
                string reflected = $"FOrbitScriptBuffer::FindDeclaredProperty(StaticClass(), TEXT(\"{field.Name}\")), &{argument}";
                bool typed = ScriptSurface.UsesContainer(type);
                if (ScriptSurface.WeakTarget(type) != null)
                {
                    method = "TransferWeak";
                    argument = reflected;
                }
                else if (typed)
                {
                    method = "TransferContainer";
                    argument = reflected;
                }
                else if (field.InterfaceType != null)
                {
                    method = "TransferInterface";
                    argument = reflected;
                }
                else if (field.ManagedObjectType != null && ScriptSurface.PointerTarget(type) == null)
                {
                    method = "TransferTypedObject";
                    argument = reflected;
                }
                else if (field.Structure is { } structure)
                {
                    method = type.IsArray ? "TransferStructArray" : "TransferStruct";
                    argument = $"{structure.Type.Name}::StaticStruct(), &{argument}";
                }
                code.AppendLine($"        case {index}:");
                if (field.FastArrayKey is { } key)
                {
                    string valueType = field.Structure!.Type.Name;
                    code.AppendLine($"            if ({write} && !this->HasAuthority()) return -4;");
                    code.AppendLine($"            return FOrbitScriptBuffer::TransferFastArray(this->{field.Name}, &{valueType}::{key}, {kind}, {buffer});");
                    continue;
                }
                bool elements = typed || type.IsArray || type == typeof(Dictionary<int, int>) || type == typeof(HashSet<int>);
                bool nested = field.Structure != null;
                if ((elements || nested) && field.Metadata?.VisibleInstanceOnly == true)
                {
                    string condition = elements && nested ? $"{kind} == 15 || {kind} == 16" : $"{kind} == {(elements ? 15 : 16)}";
                    code.AppendLine($"            if ({condition}) return FOrbitScriptBuffer::TransferInstanceElement({reflected}, {kind}, {buffer});");
                }
                else
                {
                    if (elements)
                        code.AppendLine($"            if ({kind} == 15) return FOrbitScriptBuffer::TransferElement({reflected}, {buffer});");
                    if (nested)
                        code.AppendLine($"            if ({kind} == 16) return FOrbitScriptBuffer::TransferNestedElement({reflected}, {buffer});");
                }
                code.AppendLine($"            return FOrbitScriptBuffer::{method}({argument}, {kind}, {buffer});");
            }
            EmitFallback(code, surface, $"TransferScriptValue({slot}, {kind}, {buffer})");
            code.AppendLine("        }");
            code.AppendLine("    }");
        }
        var directEvents = surface.EventSlots.Values.Where(i => i >= surface.InheritedFunctionCount &&
            !ScriptSurface.UsesFrame(surface.Functions[i])).ToArray();
        if (directEvents.Length > 0)
        {
            string input = BindingArgument(surface, "Argument");
            string result = BindingArgument(surface, "Out");
            code.AppendLine();
            code.AppendLine($"    virtual int32 InvokeScriptEvent(int32 {slot}, int32 {input}, int32& {result}) override");
            code.AppendLine("    {");
            code.AppendLine($"        switch ({slot})");
            code.AppendLine("        {");
            foreach (int index in directEvents)
            {
                var method = surface.Functions[index];
                string argument = method.GetParameters().Length == 0 ? "" : input;
                string prefix = method.ReturnType == typeof(void) ? $"{result} = 0; " : $"{result} = ";
                string call = ScriptSurface.KindOf(method) == FunctionKind.Delegate ? $"this->{method.Name}.Broadcast" : method.Name;
                code.AppendLine($"        case {index}: {prefix}{call}({argument}); return 0;");
            }
            EmitFallback(code, surface, $"InvokeScriptEvent({slot}, {input}, {result})");
            code.AppendLine("        }");
            code.AppendLine("    }");
        }
        FunctionEmitter.EmitFrameEvents(code, surface, slot, BindingArgument(surface, "Frame"));
    }
}
