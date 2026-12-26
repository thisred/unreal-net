using System.Buffers.Binary;
using System.Globalization;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Security.Cryptography;
using System.Text;
using Orbit.Bindings;

namespace Orbit.Contracts;

internal sealed record ScriptProperty(PropertyInfo Property, string Name, string NativeType, string Default)
{
    internal bool Live { get; init; }
    internal bool BlueprintReadWrite { get; init; }
    internal bool Replicated { get; init; }
    internal string? ReplicatedUsing { get; init; }
    internal string? FastArrayKey { get; init; }
    internal LifetimeCondition Condition { get; init; }
    internal bool Buffered { get; init; }
    internal ScriptPropertyMetadata? Metadata { get; init; }
    internal string? FormerName { get; init; }
    internal string? NativeFormerName => NativeType == "bool" && FormerName != null ? "b" + FormerName : FormerName;
    internal Type? ManagedObjectType { get; init; }
    internal Type? InterfaceType { get; init; }
    internal ScriptEnum? Enumeration { get; init; }
    internal ScriptStruct? Structure { get; init; }
}

internal sealed record ScriptEnum(Type Type, (string Name, byte Value)[] Entries);

internal enum ScriptActorBase { Actor, Pawn, Character, PlayerController }

internal enum FunctionKind
{
    Callable,
    BlueprintNativeEvent,
    BlueprintImplementableEvent,
    Delegate,
    Server,
    Client,
    NetMulticast
}

internal sealed partial class ScriptSurface
{
    private static readonly HashSet<string> ReservedEnumNames = new(StringComparer.Ordinal)
    {
        "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "break",
        "case", "catch", "char", "char8_t", "char16_t", "char32_t", "class", "compl", "concept", "const",
        "consteval", "constexpr", "constinit", "const_cast", "continue", "co_await", "co_return", "co_yield",
        "decltype", "default", "delete", "do", "double", "dynamic_cast", "else", "enum", "explicit", "export",
        "extern", "false", "float", "for", "friend", "goto", "if", "inline", "int", "long", "mutable",
        "namespace", "new", "noexcept", "not", "not_eq", "nullptr", "operator", "or", "or_eq", "private",
        "protected", "public", "register", "reinterpret_cast", "requires", "return", "short", "signed",
        "sizeof", "static", "static_assert", "static_cast", "struct", "switch", "template", "this",
        "thread_local", "throw", "true", "try", "typedef", "typeid", "typename", "union", "unsigned",
        "using", "virtual", "void", "volatile", "wchar_t", "while", "xor", "xor_eq", "NULL", "TRUE", "FALSE"
    };

    internal ulong Schema { get; }
    internal ScriptActorBase? ActorBase { get; }
    internal bool IsActor => ActorBase.HasValue;
    internal bool IsObject { get; }
    internal bool IsComponent { get; }
    internal bool IsSceneComponent { get; }
    internal string? NativeObjectHeader { get; }
    internal string? NativeActorHeader { get; }
    internal string? NativeBaseModule { get; }
    internal string? NativeBasePlugin { get; }
    internal Type? NativeActorRoot { get; }
    internal bool IsUClass => IsActor || IsObject || IsComponent;
    internal Type? ManagedBase { get; }
    internal int InheritedPropertyCount { get; }
    internal int InheritedFunctionCount { get; }
    internal int InheritedComponentCount { get; }
    internal bool DefaultPawn { get; }
    internal bool DefaultPlayerController { get; }
    internal bool IsViewModel { get; }
    internal bool IsGameMode => NativeActorRoot?.IsAssignableTo(typeof(AGameModeBase)) == true;
    internal Type? GameState { get; }
    internal Type? PlayerState { get; }
    internal bool OverridesDamage { get; }
    internal bool HasDamageBridge { get; }
    internal Dictionary<string, int> LiveSlots { get; } = new(StringComparer.Ordinal);
    internal Dictionary<string, int> EventSlots { get; } = new(StringComparer.Ordinal);
    internal List<ScriptProperty> Properties { get; } = [];
    internal List<MethodInfo> Functions { get; } = [];
    internal Dictionary<Type, ScriptEnum> Enumerations { get; } = [];
    internal Dictionary<Type, ScriptStruct> Structures { get; } = [];
    internal HashSet<Type> ObjectReferences { get; } = [];

    internal ScriptSurface(Type type)
    {
        const BindingFlags flags = BindingFlags.Instance | BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "ScriptType", "SendScriptEvent", "ReadScriptValue", "CallScriptFunction", "BeginPlay", "EndPlay",
            "TickComponent", "BindRegisteredActor", "DetachActor", "ReadReference", "SetScriptType", "ScriptBridge",
            "WriteScriptValue", "TransferScriptValue", "InvokeScriptEvent", "DispatchManagedDamage", "CallParentDamage",
            "CallScriptFrame", "InvokeScriptFrame", "DispatchBlueprintFrame", "ReadDefaultComponent",
            "GetOrbitScriptBridge", "InvokeOrbitParentDamage", "SetScriptTickGroup", "FName", "FText", "FGameplayTag",
            "TSubclassOf", "TSoftObjectPtr", "TSoftClassPtr", "TWeakObjectPtr", "TScriptInterface",
            "NotifyScriptReplication", "GetLifetimeReplicatedProps", "ValidateGeneratedRepEnums",
            "OutLifetimeProps", "IsSupportedForNetworking", "bReplicateUsingRegisteredSubObjectList"
        };
        IsInterface = type.IsDefined(typeof(UInterfaceAttribute), false);
        if (IsInterface)
        {
            Schema = DescribeInterface(type, names);
            return;
        }
        bool script = type.IsDefined(typeof(OrbitScriptAttribute), false);
        var declaration = type.GetCustomAttribute<UClassAttribute>(inherit: false);
        if (declaration?.GameState != null || declaration?.PlayerState != null)
        {
            if (!type.IsAssignableTo(typeof(AGameModeBase)))
                throw new InvalidDataException($"GameState and PlayerState settings require a GameMode: {type.FullName}.");
            GameState = FrameworkClass(type, declaration.GameState, typeof(AGameStateBase), nameof(UClassAttribute.GameState));
            PlayerState = FrameworkClass(type, declaration.PlayerState, typeof(APlayerState), nameof(UClassAttribute.PlayerState));
            if (GameState != null && type.IsAssignableTo(typeof(AGameMode)) != GameState.IsAssignableTo(typeof(AGameState)))
                throw new InvalidDataException($"Pair AGameMode with AGameState and AGameModeBase with AGameStateBase: {type.FullName}.");
        }
        ScriptSurface? parent = null;
        Dictionary<string, MemberInfo>? inherited = null;
        IsObject = type.IsAssignableTo(typeof(UObject));
        IsComponent = type.IsAssignableTo(typeof(UActorComponent));
        IsSceneComponent = type.IsAssignableTo(typeof(USceneComponent));
        if (script || IsObject || IsComponent) names.UnionWith(["DispatchBlueprint", "ScriptDispatch"]);
        if (IsObject || IsComponent)
        {
            var root = IsObject ? typeof(UObject) : IsSceneComponent ? typeof(USceneComponent) : typeof(UActorComponent);
            if (declaration == null)
                throw new InvalidDataException($"Missing [UClass] on {type.FullName}.");
            if (type.Name.Length < 2 || type.Name[0] != 'U' || !IsEnumIdentifier(type.Name) || !IsIdentifier(type.Name[1..]))
                throw new InvalidDataException($"[UClass] requires a U-prefixed class derived from {root.Name}: {type}.");
            if (type.FullName is not { Length: < 1024 })
                throw new InvalidDataException($"Managed {root.Name} type name is too long: {type}.");
            if (script)
                throw new InvalidDataException($"Cannot combine [OrbitScript] and [UClass] on {type}.");
            if (declaration.DefaultPawn || declaration.DefaultPlayerController ||
                type.IsDefined(typeof(ActorDefaultsAttribute), false) || type.IsDefined(typeof(CharacterDefaultsAttribute), false))
                throw new InvalidDataException($"Actor settings are not supported on a {root.Name}: {type}.");
            names.UnionWith(root.GetMembers(flags).Select(member => member.Name));
            if (IsComponent)
            {
                ReserveComponentMembers(names);
                names.UnionWith(["bReplicates", "SetIsReplicatedByDefault", "SetIsReplicated", "OnRep_IsReplicated"]);
            }
            IsWidget = type.IsSubclassOf(typeof(UUserWidget));
            IsViewModel = type.IsSubclassOf(typeof(UMVVMViewModelBase));
            if (IsWidget) ReserveWidgetMembers(names);
            if (type.IsAssignableTo(typeof(USubsystem)))
            {
                names.UnionWith(["OnWorldStart", "OnWorldStop", "Initialize", "Deinitialize", "ShouldCreateSubsystem",
                    "SupportsCreationOnDemand", "GetFunctionCallspace"]);
                if (type.IsAssignableTo(typeof(UWorldSubsystem)))
                    names.UnionWith(["GetWorldRef", "DoesSupportWorldType", "PostInitialize", "PreDeinitialize",
                        "OnWorldBeginPlay", "OnWorldEndPlay", "OnWorldComponentsUpdated",
                        "EnsureHasCalledPostInitialize", "EnsureHasCalledBeginPlay"]);
                if (type.IsAssignableTo(typeof(UGameInstanceSubsystem))) names.Add("GetGameInstance");
                if (type.IsAssignableTo(typeof(ULocalPlayerSubsystem)))
                    names.UnionWith(["GetLocalPlayer", "GetLocalPlayerChecked", "PlayerControllerChanged"]);
            }
            if (type.IsAssignableTo(typeof(UGameInstance)))
                names.UnionWith(["Init", "Shutdown", "OnStart", "StartGameInstance", "LocalPlayers", "ReceiveInit",
                    "ReceiveShutdown", "GetFirstLocalPlayerController", "HandleNetworkError", "HandleTravelError"]);
            // UHT declarations, inherited UObject members and types used in generated native bindings.
            names.UnionWith([type.Name, "None", "Super", "ThisClass", "StaticClass", "GENERATED_BODY",
                "GetClass", "GetOuter", "GetWorld", "GetFName", "GetFlags", "GetUniqueID", "ProcessEvent",
                "Serialize", "BeginDestroy", "FinishDestroy", "PostInitProperties", "PostLoad", "OrbitManagedType",
                "int32", "uint32", "uint64", "TCHAR", "FString", "FVector", "FRotator", "FTransform", "FLinearColor",
                "FMemory", "TObjectPtr", "TArray", "TMap", "TSet", "UObject", "AActor", "FOrbitScriptBuffer",
                "FOrbitCallFrame", "UFunction", "FProperty", "MoveTemp", "FindFProperty"]);
            if (IsObject && type.BaseType is { } native && native.Assembly == typeof(UObject).Assembly &&
                native.GetCustomAttribute<NativeObjectBaseAttribute>(inherit: false) is { } binding)
            {
                NativeObjectHeader = binding.Header;
                NativeBaseModule = binding.Module;
                NativeBasePlugin = binding.Plugin;
                names.UnionWith(binding.ReservedMembers);
                names.UnionWith(native.GetMembers(flags).Select(member => member.Name));
                names.UnionWith([native.Name, "IOrbitObjectBinding", "UOrbitObjectBinding", "_getUObject"]);
            }
            else if (type.BaseType != root)
            {
                ManagedBase = type.BaseType!;
                if (!ManagedBase.IsDefined(typeof(UClassAttribute), false))
                    throw new InvalidDataException($"Missing [UClass] on {root.Name} base {ManagedBase.FullName} of {type.FullName}.");
                parent = new ScriptSurface(ManagedBase);
            }
        }
        else if (declaration is { } actor)
        {
            if (script || type.Name.Length < 2 || type.Name[0] != 'A' || !type.IsAssignableTo(typeof(AActor)))
            {
                throw new InvalidDataException($"[UClass] requires an A-prefixed class derived from AActor or a supported Actor base: {type}.");
            }
            ActorBase = ResolveActorBase(type.BaseType);
            if (type.BaseType is { } native && native.Assembly == typeof(AActor).Assembly &&
                native.GetCustomAttribute<NativeActorBaseAttribute>(inherit: false) is { } binding)
            {
                NativeActorRoot = native;
                NativeActorHeader = binding.Header;
                NativeBaseModule = binding.Module;
                NativeBasePlugin = binding.Plugin;
                ActorBase = ScriptActorBase.Actor;
            }
            else if (!IsActor)
            {
                ManagedBase = type.BaseType!;
                if (!ManagedBase.IsDefined(typeof(UClassAttribute), false))
                    throw new InvalidDataException($"Missing [UClass] on actor base {ManagedBase.FullName} of {type.FullName}.");
                parent = new ScriptSurface(ManagedBase);
                ActorBase = parent.ActorBase;
                NativeActorRoot = parent.NativeActorRoot;
            }
            DefaultPawn = actor.DefaultPawn;
            DefaultPlayerController = actor.DefaultPlayerController;
            if (DefaultPawn && DefaultPlayerController)
            {
                throw new InvalidDataException($"Cannot select both DefaultPawn and DefaultPlayerController on {type}.");
            }
            if (type.IsAbstract && (DefaultPawn || DefaultPlayerController))
            {
                throw new InvalidDataException($"DefaultPawn and DefaultPlayerController require a concrete class: {type}.");
            }
            if (DefaultPawn && ActorBase is not (ScriptActorBase.Pawn or ScriptActorBase.Character))
            {
                throw new InvalidDataException($"DefaultPawn requires APawn or ACharacter: {type}.");
            }
            if (DefaultPlayerController && ActorBase != ScriptActorBase.PlayerController)
            {
                throw new InvalidDataException($"DefaultPlayerController requires APlayerController: {type}.");
            }
            names.UnionWith(typeof(AActor).GetMembers(flags).Select(member => member.Name));
            names.UnionWith(["bReplicates", "OnRep_Owner", "OnRep_Instigator", "OnRep_AttachmentReplication",
                "OnRep_ReplicateMovement", "OnRep_ReplicatedMovement"]);
            if (NativeActorRoot != null)
            {
                names.UnionWith(NativeActorRoot.GetMembers(flags).Select(member => member.Name));
                for (var root = NativeActorRoot; root != null && root != typeof(AActor); root = root.BaseType)
                    if (root.GetCustomAttribute<NativeActorBaseAttribute>(false) is { } actorBinding)
                        names.UnionWith(actorBinding.ReservedMembers);
                names.UnionWith([NativeActorRoot.Name, "IOrbitManagedOwner", "UOrbitManagedOwner", "_getUObject",
                    "CreateOrbitScriptBridge", "OrbitActorBridge", "Super", "ThisClass", "StaticClass",
                    "RootComponent", "PrimaryActorTick", "Tags", "OnConstruction", "PostInitializeComponents"]);
            }
            else if (ActorBase != ScriptActorBase.Actor)
            {
                var nativeBase = ActorBase switch
                {
                    ScriptActorBase.Pawn => typeof(APawn),
                    ScriptActorBase.Character => typeof(ACharacter),
                    ScriptActorBase.PlayerController => typeof(APlayerController),
                    _ => throw new InvalidDataException($"Unsupported actor base on {type}.")
                };
                names.UnionWith(nativeBase.GetMembers(flags).Select(member => member.Name));
                ReservePlayerMembers(names);
            }
            var damage = type.GetMethod(nameof(AActor.TakeDamage), flags, [typeof(float)]);
            // The first native override already dispatches virtually on the current
            // C# instance. A further C# override must not change the native schema.
            OverridesDamage = parent?.HasDamageBridge != true && damage?.DeclaringType == type &&
                damage.GetBaseDefinition().DeclaringType == typeof(AActor);
            HasDamageBridge = OverridesDamage || parent?.HasDamageBridge == true;
        }
        else if (type.IsAssignableTo(typeof(AActor)))
        {
            throw new InvalidDataException($"Missing [UClass] on {type.FullName}.");
        }
        if (parent != null)
        {
            inherited = InheritMembers(parent, names);
            EditorPreview = parent.EditorPreview;
            InheritedPropertyCount = Properties.Count;
            InheritedFunctionCount = Functions.Count;
            InheritedComponentCount = Components.Count;
        }
        RequiredOwner = ResolveRequiredOwner(type, parent);
        List<(int Slot, UPropertyAttribute Options)>? metadata = null;
        var members = type.GetMembers(IsUClass ? flags | BindingFlags.DeclaredOnly : flags);
        foreach (var member in members.OrderBy(m => m.Name, StringComparer.Ordinal))
        {
            if ((IsObject || IsComponent) && (member.IsDefined(typeof(CameraDefaultsAttribute)) || member.IsDefined(typeof(EditorPreviewAttribute))))
                throw new InvalidDataException($"Actor settings are not supported on a {(IsObject ? "UObject" : "component")}: {type.Name}.{member.Name}.");
            if (IsActor && member is MethodInfo factory && ScriptEditorPreview.Read(factory) is { } preview)
            {
                if (EditorPreview != null)
                    throw new InvalidDataException($"Only one editor preview factory is allowed in the hierarchy of {type.FullName}.");
                EditorPreview = preview;
            }
            if (member is PropertyInfo camera && camera.IsDefined(typeof(CameraDefaultsAttribute)) &&
                (camera.PropertyType.Name != "UCameraComponent" || !ComponentTypes.CreationHeaders.ContainsKey(camera.PropertyType) ||
                 !camera.IsDefined(typeof(DefaultComponentAttribute))))
                throw new InvalidDataException($"[CameraDefaults] requires a [DefaultComponent] UCameraComponent on {type.Name}.{camera.Name}.");
            if (inherited != null && inherited.TryGetValue(member.Name, out var original))
            {
                ValidateOverride(member, original);
                continue;
            }
            if (IsUClass && member is PropertyInfo reflected &&
                (reflected.GetMethod is { IsVirtual: true, IsFinal: false } || reflected.SetMethod is { IsVirtual: true, IsFinal: false }) &&
                (reflected.IsDefined(typeof(UPropertyAttribute)) || reflected.IsDefined(typeof(DefaultComponentAttribute)) ||
                    reflected.IsDefined(typeof(ActorClassPropertyAttribute)) || reflected.IsDefined(typeof(BindWidgetAttribute)) ||
                    reflected.IsDefined(typeof(BindComponentAttribute))))
                throw new InvalidDataException($"Reflected properties must be non-virtual: {type.Name}.{reflected.Name}.");
            string? formerName = member is PropertyInfo previous ? ReadFormerName(previous) : null;
            if (formerName != null && (!IsUClass || !member.IsDefined(typeof(UPropertyAttribute))))
                throw new InvalidDataException($"[FormerlySerializedAs] requires a [UProperty] on a [UClass] or [UStruct]: {type.Name}.{member.Name}.");
            if (member is PropertyInfo bound && bound.GetCustomAttribute<BindComponentAttribute>() is { } binding)
            {
                CheckName(names, bound.Name);
                AddBoundComponent(bound, binding);
                continue;
            }
            if (member is PropertyInfo widget && widget.GetCustomAttribute<BindWidgetAttribute>() is { } widgetBinding)
            {
                CheckName(names, widget.Name);
                AddBoundWidget(type, widget, widgetBinding);
                continue;
            }
            if (member is PropertyInfo selection && selection.GetCustomAttribute<ActorClassPropertyAttribute>() is { } actorClass)
            {
                CheckName(names, selection.Name);
                AddActorClass(selection, actorClass);
                continue;
            }
            if (member is PropertyInfo property && property.GetCustomAttribute<DefaultComponentAttribute>() is { } componentAttribute)
            {
                CheckName(names, property.Name);
                AddDefaultComponent(property, componentAttribute);
                continue;
            }
            if (member is PropertyInfo p && p.IsDefined(typeof(UPropertyAttribute)))
            {
                var attributes = p.GetCustomAttributes<UPropertyAttribute>().ToArray();
                if (attributes.Length != 1)
                {
                    throw new InvalidDataException($"Expected exactly one property attribute on {type.Name}.{p.Name}.");
                }
                var attr = attributes[0];
                if (p.GetMethod is not { IsPublic: true, IsStatic: false } || p.SetMethod == null ||
                    p.GetIndexParameters().Length != 0)
                {
                    throw new InvalidDataException($"Expected readable and writable instance property {type.Name}.{p.Name}.");
                }
                if (attr.IsReplicated || attr.Condition != LifetimeCondition.None || attr.FastArrayKey != null) ValidateReplication(p, attr);
                if (IsObject) ValidateObjectProperty(p, attr);
                if (IsViewModel && (!attr.VisibleInstanceOnly || attr.IsReplicated ||
                    (p.PropertyType != typeof(int) && p.PropertyType != typeof(float) && p.PropertyType != typeof(bool))))
                    throw new InvalidDataException($"Use a VisibleInstanceOnly int, float or bool for MVVM FieldNotify on {type.Name}.{p.Name}.");
                var field = Describe(p, attr);
                if (attr.BlueprintReadWrite && attr.VisibleInstanceOnly)
                    throw new InvalidDataException($"VisibleInstanceOnly and BlueprintReadWrite conflict on {type.Name}.{p.Name}.");
                if (attr.IsLive)
                {
                    if (!p.IsDefined(typeof(GeneratedBindingAttribute)) || !p.SetMethod.IsPublic ||
                        ((field.ManagedObjectType != null || field.InterfaceType != null || attr.IsReplicated) &&
                            p.SetMethod.ReturnParameter.GetRequiredCustomModifiers().Contains(typeof(IsExternalInit))) ||
                        field.NativeType == "FOrbitComponentReference")
                    {
                        throw new InvalidDataException($"Use a supported generated public partial property for {type.Name}.{p.Name}.");
                    }
                    field = field with { Live = true, BlueprintReadWrite = attr.BlueprintReadWrite,
                        Replicated = attr.IsReplicated, ReplicatedUsing = attr.ReplicatedUsing, Condition = attr.Condition,
                        FastArrayKey = attr.FastArrayKey };
                    LiveSlots.Add(p.Name, Properties.Count);
                }
                CheckName(names, field.Name);
                if (formerName != null) field = field with { FormerName = formerName };
                if (attr.HasMetadata) (metadata ??= []).Add((Properties.Count, attr));
                Properties.Add(field);
            }
            if (member is MethodInfo method && (method.IsDefined(typeof(UFunctionAttribute)) || Hook(method) != null))
            {
                if (Hook(method) == null) CheckName(names, method.Name);
                var kind = KindOf(method);
                if (ExposesCallStatus(method))
                {
                    if (!IsUClass || kind != FunctionKind.Callable || method.Name.Length + "WithStatus".Length > 1023)
                        throw new InvalidDataException($"ExposeCallStatus requires a synchronous [UClass] callable: {type.Name}.{method.Name}.");
                    CheckName(names, method.Name + "WithStatus");
                }
                if (IsRpc(kind)) ValidateRpc(method);
                if (kind != FunctionKind.Callable)
                {
                    if (IsUClass && method.IsVirtual && !method.IsFinal)
                        throw new InvalidDataException($"Blueprint event and delegate declarations must be non-virtual: {type.Name}.{method.Name}.");
                    if (!method.IsDefined(typeof(GeneratedBindingAttribute)))
                    {
                        throw new InvalidDataException($"Blueprint events must be partial methods: {type.Name}.{method.Name}.");
                    }
                    EventSlots.Add(method.Name, Functions.Count);
                    if (IsNativeEvent(kind))
                    {
                        CheckName(names, method.Name + "_Implementation");
                        var implementation = NativeImplementation(method);
                        if (IsRpc(kind) && !implementation.IsPrivate)
                            throw new InvalidDataException($"Expected a private RPC implementation: {type.Name}.{implementation.Name}.");
                    }
                }
                Functions.Add(method);
            }
        }
        ActorDefaults = ResolveActorDefaults(type, parent?.ActorDefaults);
        (DeclaredCharacterDefaults, CharacterDefaults) = ResolveCharacterDefaults(type, parent?.CharacterDefaults);
        if (!IsUClass && !script)
        {
            if (Properties.Count + Functions.Count != 0)
            {
                throw new InvalidDataException($"Missing [OrbitScript] on {type.FullName}.");
            }
            return;
        }
        if (!type.IsPublic || type.IsGenericType || (!IsUClass && !type.IsAssignableTo(typeof(ActorScript))) ||
            !HasDefaultConstructor(type) || !type.FullName!.Split('.').All(IsIdentifier))
        {
            string kind = IsObject ? "UObject" : IsActor ? "Actor" : IsComponent ? "component" : "concrete actor script";
            throw new InvalidDataException($"Expected a public {kind} with a default constructor: {type}.");
        }

        // Check both CLR and reflected names, including inherited aliases and UE's bool prefix.
        if (Properties.Any(field => field.FormerName != null))
        {
            var declared = Properties.Select(field => field.Property.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
            foreach (var field in Properties)
            {
                if (field.FormerName is { } previous && (!declared.Add(previous) || !names.Add(field.NativeFormerName!)))
                    throw new InvalidDataException($"Conflicting former property name '{previous}' on {type.Name}.{field.Property.Name}.");
            }
        }

        // Resolve conditions after collecting every property so declaration order is immaterial.
        if (metadata != null) ApplyMetadata(metadata);
        if (DeclaresNetworking) ValidateRepNotifies(type);
        ResolveInterfaces(type, parent, names);
        // An SCS root is also a Blueprint variable. The native root can still
        // use a name that overlaps a reflected field, function or former alias.
        RootNameConflict = ActorDefaults?.RootName is { } rootName &&
            !rootName.Equals("OrbitRoot", StringComparison.OrdinalIgnoreCase) &&
            (names.Contains(rootName) || ReservedComponentNames.Contains(rootName));

        // The native class and the candidate DLL must agree on both slot order and signatures.
        string prefix = IsObject ? "orbit-object-v1/" : IsActor ? "orbit-actor-v2/" :
            IsSceneComponent ? "orbit-scene-component-v1/" : IsComponent ? "orbit-component-v1/" : "orbit-script-v2/";
        var shape = new StringBuilder(prefix).Append(type.FullName);
        if (NativeObjectHeader != null) shape.Append("|native-object:").Append(type.BaseType!.FullName);
        if (type.GetCustomAttribute<BehaviorTaskAttribute>(false) is { } task)
        {
            if (type.BaseType?.FullName != "Orbit.Bindings.Native.AIModule.Bases.UBTTaskNode" ||
                !Functions.Any(m => m.Name == task.Method && KindOf(m) == FunctionKind.Callable &&
                    m.ReturnType == typeof(bool) && m.GetParameters() is [var actorPin] && actorPin.ParameterType == typeof(AActor)))
                throw new InvalidDataException($"{type.Name} requires a UBTTaskNode base and a [UFunction] bool method taking AActor.");
            CheckName(names, "ExecuteTask");
            shape.Append("|bt-task:").Append(task.Method);
        }
        var gasAttributes = type.GetCustomAttributes<GameplayAttributeAttribute>(false).OrderBy(a => a.Name, StringComparer.Ordinal);
        foreach (var attribute in gasAttributes)
        {
            if (type.BaseType?.FullName != "Orbit.Bindings.Native.GameplayAbilities.Bases.UAttributeSet" ||
                string.IsNullOrEmpty(attribute.Name) || !float.IsFinite(attribute.Initial))
                throw new InvalidDataException($"{type.Name} requires a UAttributeSet base, an attribute name and a finite initial value.");
            CheckName(names, attribute.Name);
            shape.Append("|gas-attribute:").Append(attribute.Name).Append('=').Append(attribute.Initial.ToString("R", CultureInfo.InvariantCulture));
        }
        foreach (var modifier in type.GetCustomAttributes<GameplayModifierAttribute>(false))
        {
            if (!type.IsDefined(typeof(TimedGameplayEffectAttribute), false) || !float.IsFinite(modifier.Amount) ||
                modifier.Set == null || !modifier.Set.IsDefined(typeof(UClassAttribute), false) ||
                !modifier.Set.GetCustomAttributes<GameplayAttributeAttribute>(false).Any(a => a.Name == modifier.Name))
                throw new InvalidDataException($"Expected a timed effect modifying a declared [GameplayAttribute] on {type.Name}.");
            shape.Append("|gas-modifier:").Append(modifier.Set.FullName).Append('.').Append(modifier.Name)
                .Append('=').Append(modifier.Amount.ToString("R", CultureInfo.InvariantCulture));
        }
        var delay = type.GetCustomAttribute<DelayedServerAbilityAttribute>(false);
        if (type.IsDefined(typeof(InstantServerAbilityAttribute), false) || delay != null)
        {
            if (NativeObjectHeader == null || type.BaseType?.FullName != "Orbit.Bindings.Native.GameplayAbilities.Bases.UGameplayAbility" ||
                type.GetMethod("Override_K2_ActivateAbility", BindingFlags.Public | BindingFlags.Instance | BindingFlags.DeclaredOnly,
                    null, Type.EmptyTypes, null)?.GetBaseDefinition().DeclaringType != type.BaseType)
                throw new InvalidDataException($"{type.Name} must directly derive from UGameplayAbility and override Override_K2_ActivateAbility.");
            if (delay == null) shape.Append("|instant-server-ability");
            else
            {
                if (type.IsDefined(typeof(InstantServerAbilityAttribute), false) || !float.IsFinite(delay.Seconds) || delay.Seconds <= 0)
                    throw new InvalidDataException($"{type.Name} requires a single server ability mode and a finite positive delay.");
                CheckName(names, "OrbitAbilityTaskFinished");
                shape.Append("|delayed-server-ability:").Append(delay.Seconds.ToString("R", CultureInfo.InvariantCulture));
            }
        }
        if (type.GetCustomAttribute<TimedGameplayEffectAttribute>() is { } timed)
        {
            if (NativeObjectHeader == null || type.BaseType?.FullName != "Orbit.Bindings.Native.GameplayAbilities.Bases.UGameplayEffect" ||
                !float.IsFinite(timed.Seconds) || timed.Seconds <= 0)
                throw new InvalidDataException($"{type.Name} must directly derive from UGameplayEffect and have a positive finite duration.");
            shape.Append("|effect-duration:").Append(timed.Seconds.ToString("R", CultureInfo.InvariantCulture));
        }
        if (NativeActorHeader != null) shape.Append("|native-actor:").Append(type.BaseType!.FullName);
        if (type.IsAbstract) shape.Append("|abstract");
        if (parent != null)
            shape.Append("|base:").Append(ManagedBase!.FullName).Append(':').Append(parent.Schema.ToString("X16", CultureInfo.InvariantCulture));
        // Preserve the existing schema for AActor, AActor<TState> and component scripts.
        if (ActorBase is { } actorBase && actorBase != ScriptActorBase.Actor)
        {
            shape.Append("|base:A").Append(actorBase);
        }
        if (DefaultPawn) shape.Append("|default:Pawn");
        if (DefaultPlayerController) shape.Append("|default:PlayerController");
        if (GameState != null) shape.Append("|game-state:").Append(GameState.FullName);
        if (RequiredOwner != null) shape.Append("|requires-owner:").Append(RequiredOwner.FullName);
        if (PlayerState != null) shape.Append("|player-state:").Append(PlayerState.FullName);
        ActorDefaults?.AppendTo(shape);
        CharacterDefaults?.AppendTo(shape, "character-defaults");
        if (EditorPreview is { } scene)
            shape.Append("|editor-preview:").Append(scene.Name).Append(':').Append(scene.LightScaleProperty);
        if (OverridesDamage) shape.Append("|override:TakeDamage");
        foreach (var contract in DeclaredInterfaces) AppendInterface(shape, "implements", contract);
        foreach (var bound in BoundComponents.Where(c => c.Property.DeclaringType == type))
            shape.Append("|bound-component:").Append(bound.Metadata);
        foreach (var widget in BoundWidgets.Where(w => w.Property.DeclaringType == type))
            shape.Append(widget.Optional ? "|optional-widget:" : "|widget:")
                .Append(widget.Property.PropertyType.Name).Append(':').Append(widget.Property.Name);
        foreach (var field in Properties.Skip(InheritedPropertyCount))
        {
            shape.Append(field.Live ? "|live:" : "|read:").Append(field.NativeType).Append(':').Append(field.Name).Append('=').Append(field.Default);
            if (field.NativeFormerName is { } former) shape.Append("|formerName:").Append(former);
            if (field.Replicated)
                shape.Append(field.BlueprintReadWrite ? "|replicated:rw:" : "|replicated:ro:").Append(field.ReplicatedUsing);
            if (field.FastArrayKey != null) shape.Append("|fastArray:").Append(field.FastArrayKey);
            if (field.Condition != LifetimeCondition.None) shape.Append("|condition:").Append(field.Condition);
            field.Metadata?.AppendTo(shape);
            AppendObjectReference(shape, field.ManagedObjectType);
            if (field.InterfaceType is { } contract) AppendInterface(shape, "interface-value", contract);
            if (field.Enumeration is { } enumeration)
            {
                Enumerations.TryAdd(enumeration.Type, enumeration);
                AppendEnum(shape, enumeration);
            }
            if (field.Structure is { } structure)
            {
                AppendStruct(shape, structure);
            }
        }
        OrderDefaultComponents(shape, InheritedComponentCount);
        if (Components.Skip(InheritedComponentCount).Any(c => c.IsManaged && HasComponentNetworking(c.Property.PropertyType)))
        {
            DeclaresNetworking = RequiresNativeNetworking = true;
            shape.Append("|replicated-component");
        }
        foreach (var selection in ActorClasses.Skip(parent?.ActorClasses.Count ?? 0))
            shape.Append("|actor-class:").Append(selection.Property.Name).Append(':').Append(selection.BaseType);
        var nullability = new NullabilityInfoContext();
        foreach (var function in Functions.Skip(InheritedFunctionCount))
        {
            AppendFunction(shape, function, nullability);
        }
        Schema = BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape.ToString())));
    }

    private bool HasDefaultConstructor(Type type)
    {
        if (!type.IsAbstract) return type.GetConstructor(Type.EmptyTypes) != null;
        if (!IsUClass) return false;
        var ctor = type.GetConstructor(BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance, Type.EmptyTypes);
        return ctor != null && (ctor.IsPublic || ctor.IsFamily || ctor.IsFamilyOrAssembly);
    }

    // A typed pin needs a generated class. Unmarked engine proxies and the USceneComponent
    // snapshot selector do not represent a managed component instance.
    private static bool IsManagedObjectType(Type type) =>
        (type.IsSubclassOf(typeof(UObject)) || type.IsSubclassOf(typeof(AActor)) || type.IsSubclassOf(typeof(UActorComponent))) &&
        type.IsDefined(typeof(UClassAttribute), false);

    internal static Type? WeakTarget(Type type)
    {
        if (!type.IsGenericType || type.GetGenericTypeDefinition() != typeof(TWeakObjectPtr<>)) return null;
        var target = type.GetGenericArguments()[0];
        if (target == typeof(AActor) || target == typeof(UObject) || target == typeof(UActorComponent) ||
            target == typeof(USceneComponent) || IsManagedObjectType(target)) return target;
        throw new InvalidDataException($"Unsupported weak reference target {target}. Use AActor, UObject, UActorComponent, USceneComponent or a [UClass] script.");
    }

    internal static string? AssetHeader(Type target)
    {
        if (target == typeof(UDataAsset) || target == typeof(UPrimaryDataAsset)) return "Engine/DataAsset.h";
        if (target == typeof(UDataTable)) return "Engine/DataTable.h";
        if (target == typeof(UPhysicalMaterial)) return "PhysicalMaterials/PhysicalMaterial.h";
        if (target == typeof(UStaticMesh)) return "Engine/StaticMesh.h";
        if (target == typeof(UTexture)) return "Engine/Texture.h";
        if (target == typeof(UTexture2D)) return "Engine/Texture2D.h";
        if (target == typeof(UMaterialInterface)) return "Materials/MaterialInterface.h";
        if (target == typeof(UMaterial)) return "Materials/Material.h";
        if (target == typeof(USoundBase)) return "Sound/SoundBase.h";
        return null;
    }

    internal static Type? PointerTarget(Type type)
    {
        if (!type.IsGenericType) return null;
        var wrapper = type.GetGenericTypeDefinition();
        bool soft = wrapper == typeof(TSoftObjectPtr<>) || wrapper == typeof(TSoftClassPtr<>);
        if (!soft && wrapper != typeof(TSubclassOf<>)) return null;
        var target = type.GetGenericArguments()[0];
        if (target == typeof(AActor) || target == typeof(APawn) || target == typeof(ACharacter) ||
            target == typeof(APlayerController) || target == typeof(UObject) || target == typeof(UActorComponent) ||
            target == typeof(USceneComponent) || IsManagedObjectType(target) || soft && AssetHeader(target) != null)
            return target;
        throw new InvalidDataException($"Unsupported {wrapper.Name[..^2]} target {target}.");
    }

    // UE invokes the parent's generated methods on child instances. Preserve their original
    // slot indices and MethodInfo rather than sorting inherited and declared members together.
    private Dictionary<string, MemberInfo> InheritMembers(ScriptSurface parent, HashSet<string> names)
    {
        // ManagedBase describes inheritance. ObjectReferences tracks only actual typed pins
        // and fields, including references to a class's own parent.
        ObjectReferences.UnionWith(parent.ObjectReferences);
        foreach (var entry in parent.Structures) Structures.Add(entry.Key, entry.Value);
        foreach (var entry in parent.Enumerations) Enumerations.Add(entry.Key, entry.Value);
        foreach (var entry in parent.LiveSlots) LiveSlots.Add(entry.Key, entry.Value);
        foreach (var entry in parent.EventSlots) EventSlots.Add(entry.Key, entry.Value);
        Properties.AddRange(parent.Properties);
        Functions.AddRange(parent.Functions);
        Components.AddRange(parent.Components);
        BoundComponents.AddRange(parent.BoundComponents);
        ActorClasses.AddRange(parent.ActorClasses);
        BoundWidgets.AddRange(parent.BoundWidgets);

        var inherited = new Dictionary<string, MemberInfo>(StringComparer.Ordinal);
        foreach (var component in BoundComponents)
        {
            CheckName(names, component.Property.Name);
            inherited.Add(component.Property.Name, component.Property);
        }
        foreach (var widget in BoundWidgets)
        {
            CheckName(names, widget.Property.Name);
            inherited.Add(widget.Property.Name, widget.Property);
        }
        foreach (var field in Properties)
        {
            CheckName(names, field.Name);
            inherited.Add(field.Property.Name, field.Property);
        }
        foreach (var component in Components)
        {
            CheckName(names, component.Name);
            inherited.Add(component.Name, component.Property);
        }
        foreach (var selection in ActorClasses)
        {
            CheckName(names, selection.Property.Name);
            inherited.Add(selection.Property.Name, selection.Property);
        }
        foreach (var method in Functions)
        {
            if (Hook(method) == null) CheckName(names, method.Name);
            if (ExposesCallStatus(method)) CheckName(names, method.Name + "WithStatus");
            inherited.Add(method.Name, method);
            if (IsNativeEvent(KindOf(method)))
            {
                var implementation = NativeImplementation(method);
                CheckName(names, implementation.Name);
                inherited.Add(implementation.Name, implementation);
            }
        }
        return inherited;
    }

    private static void ValidateOverride(MemberInfo member, MemberInfo original)
    {
        if (member is not MethodInfo method || original is not MethodInfo parent ||
            method.GetBaseDefinition() != parent.GetBaseDefinition() || method.ReturnType != parent.ReturnType)
            throw new InvalidDataException($"{member.DeclaringType!.Name}.{member.Name} hides inherited member {original.DeclaringType!.Name}.{original.Name}.");
        if (method.IsDefined(typeof(UFunctionAttribute), false))
            throw new InvalidDataException($"Do not repeat [UFunction] on override {method.DeclaringType!.Name}.{method.Name}.");
    }

    // Record the managed route, not just the short UE name. Never recurse through the
    // referenced object's own fields: two classes may legally refer to one another.
    private void AppendObjectReference(StringBuilder shape, Type? target)
    {
        if (target == null) return;
        ObjectReferences.Add(target);
        // UObjects and components can have the same U-prefixed name across versions,
        // but they use different handle tables and wire tags.
        shape.Append(target.IsSubclassOf(typeof(USceneComponent)) ? "|scene-component:" :
            target.IsSubclassOf(typeof(UActorComponent)) ? "|component:" : "|object:").Append(target.FullName);
    }

    private static void ValidateObjectProperty(PropertyInfo property, UPropertyAttribute options)
    {
        string member = $"{property.DeclaringType!.Name}.{property.Name}";
        if (!options.IsLive)
            throw new InvalidDataException($"UObject properties require BlueprintReadWrite or VisibleInstanceOnly on {member}.");
        if (property.SetMethod!.ReturnParameter.GetRequiredCustomModifiers().Contains(typeof(IsExternalInit)))
            throw new InvalidDataException($"Expected a public setter on {member}.");
        var type = property.PropertyType;
        if (property.Name.Length + (type == typeof(bool) ? 1 : 0) > 1023)
            throw new InvalidDataException($"UObject property name is too long on {member}.");
        // Describe checks the same set of live value types for objects, Actors and components.
        if (type.IsClass)
        {
            bool reference = IsReference(type);
            var info = new NullabilityInfoContext().Create(property);
            var expected = reference ? NullabilityState.Nullable : NullabilityState.NotNull;
            if (info.ReadState != expected || info.WriteState != expected)
                throw new InvalidDataException($"Expected {type.Name}{(reference ? "?" : "")} on {member}.");
        }
    }

    private Type? FrameworkClass(Type owner, Type? target, Type root, string setting)
    {
        if (target == null) return null;
        if (!target.IsSubclassOf(root) || target.IsAbstract || target.IsGenericType ||
            !target.IsDefined(typeof(UClassAttribute), false))
            throw new InvalidDataException($"{setting} requires a concrete [UClass] derived from {root.Name} on {owner.FullName}.");
        // Reuse native dependency validation, including exports spanning multiple game assemblies.
        ObjectReferences.Add(target);
        return target;
    }

    private static ScriptActorBase? ResolveActorBase(Type? parent)
    {
        if (parent == typeof(AActor) ||
            parent is { IsGenericType: true } && parent.GetGenericTypeDefinition() == typeof(AActor<>))
        {
            return ScriptActorBase.Actor;
        }
        if (parent == typeof(APawn)) return ScriptActorBase.Pawn;
        if (parent == typeof(ACharacter)) return ScriptActorBase.Character;
        if (parent == typeof(APlayerController)) return ScriptActorBase.PlayerController;
        return null;
    }

    // UE also reserves reflected fields and native subobject names that aren't members of the C# proxies.
    private void ReservePlayerMembers(HashSet<string> names)
    {
        names.UnionWith(["PlayerState", "InputComponent"]);
        if (ActorBase == ScriptActorBase.PlayerController)
        {
            names.UnionWith(["Pawn", "Character", "Player", "TransformComponent", "TransformComponent0",
                "ControlRotation", "PlayerCameraManager", "PlayerCameraManagerClass", "PlayerInput", "MyHUD",
                "AcknowledgedPawn", "OnPossessedPawnChanged", "bShowMouseCursor", "bEnableClickEvents"]);
            return;
        }
        names.UnionWith(["Controller", "PreviousController", "AutoPossessPlayer", "AutoPossessAI", "AIControllerClass",
            "BaseEyeHeight", "bUseControllerRotationPitch", "bUseControllerRotationYaw", "bUseControllerRotationRoll"]);
        if (ActorBase == ScriptActorBase.Character)
        {
            names.UnionWith(["Mesh", "CapsuleComponent", "CharacterMovement", "ArrowComponent",
                "CharacterMesh0", "CollisionCylinder", "CharMoveComp", "Arrow", "JumpMaxCount",
                "JumpCurrentCount", "JumpMaxHoldTime", "bIsCrouched", "bPressedJump"]);
        }
    }

    internal static FunctionKind KindOf(MethodInfo method)
    {
        if (Hook(method) != null)
        {
            if (method.IsDefined(typeof(UFunctionAttribute), false))
                throw new InvalidDataException($"Native override {method.Name} already has a UE declaration.");
            return FunctionKind.Callable;
        }
        var attributes = method.GetCustomAttributes<UFunctionAttribute>().ToArray();
        if (attributes.Length != 1)
        {
            throw new InvalidDataException($"Expected exactly one function or delegate attribute on {method.Name}.");
        }
        var attribute = attributes[0];
        if (attribute.Server || attribute.Client || attribute.NetMulticast || attribute.Reliable)
            return RpcKind(method, attribute);
        if (attribute is UDelegateAttribute)
        {
            if (attribute.BlueprintNativeEvent || attribute.BlueprintImplementableEvent || method.ReturnType != typeof(void))
            {
                throw new InvalidDataException($"Expected a void multicast delegate without Blueprint event flags on {method.Name}.");
            }
            return FunctionKind.Delegate;
        }
        if (attribute.BlueprintNativeEvent && attribute.BlueprintImplementableEvent)
        {
            throw new InvalidDataException($"Conflicting Blueprint event modes on {method.Name}.");
        }
        if (attribute.BlueprintNativeEvent)
        {
            return FunctionKind.BlueprintNativeEvent;
        }
        return attribute.BlueprintImplementableEvent ? FunctionKind.BlueprintImplementableEvent : FunctionKind.Callable;
    }

    internal static MethodInfo NativeImplementation(MethodInfo method)
    {
        const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.ExactBinding;
        var parameters = method.GetParameters();
        var implementation = method.DeclaringType!.GetMethod(method.Name + "_Implementation", 0, flags, null,
            parameters.Select(p => p.ParameterType).ToArray(), null);
        if (implementation == null || implementation.ReturnType != method.ReturnType ||
            implementation.IsDefined(typeof(UFunctionAttribute)) ||
            !parameters.Select(p => (p.IsIn, p.IsOut)).SequenceEqual(implementation.GetParameters().Select(p => (p.IsIn, p.IsOut))))
        {
            throw new InvalidDataException($"Missing or invalid {method.DeclaringType.Name}.{method.Name}_Implementation.");
        }
        return implementation;
    }

    internal static string ParameterName(ParameterInfo parameter)
    {
        string? name = parameter.Name;
        return string.IsNullOrEmpty(name) ? "" : char.ToUpperInvariant(name[0]) + name[1..];
    }

    private static void CheckName(HashSet<string> names, string name)
    {
        if (!IsEnumIdentifier(name) || !names.Add(name))
        {
            throw new InvalidDataException($"Invalid or duplicate UE member name '{name}'.");
        }
    }

    private static bool IsIdentifier(string name)
    {
        return name.Length > 0 && char.IsAsciiLetter(name[0]) && name.All(c => char.IsAsciiLetterOrDigit(c) || c == '_');
    }

    private static ScriptProperty Describe(PropertyInfo p, UPropertyAttribute attribute)
    {
        object? value = attribute.DefaultValue;
        if (p.PropertyType == typeof(USceneComponent) && value == null)
        {
            return new(p, p.Name, "FOrbitComponentReference", "");
        }
        if (attribute.IsLive && value == null)
        {
            var type = p.PropertyType;
            if (type == typeof(double)) value = 0d;
            if (attribute.IsReplicated)
            {
                if (type == typeof(int)) value = 0;
                if (type == typeof(bool)) value = false;
                if (type == typeof(float)) value = 0f;
            }
            if (type.IsEnum)
            {
                var enumeration = DescribeEnum(type);
                return new(p, p.Name, type.Name, $"{type.Name}::{enumeration.Entries[0].Name}")
                {
                    Buffered = true,
                    Enumeration = enumeration
                };
            }
            if (type == typeof(string))
            {
                return new(p, p.Name, "FString", "") { Buffered = true };
            }
            if (type == typeof(FVector) || IsNativeText(type) || IsNativeStruct(type))
            {
                return new(p, p.Name, type.Name, NativeDefault(type.Name)!) { Buffered = true };
            }
            if (type.IsGenericType && type.GetGenericTypeDefinition() == typeof(TScriptInterface<>))
            {
                Type contract = type.GetGenericArguments()[0];
                if (!contract.IsInterface || !contract.IsDefined(typeof(UInterfaceAttribute), false))
                    throw new InvalidDataException($"TScriptInterface requires a [UInterface] target on {p.DeclaringType!.Name}.{p.Name}.");
                return new(p, p.Name, $"TScriptInterface<{contract.Name}>", "") { Buffered = true, InterfaceType = contract };
            }
            if (PointerTarget(type) is { } target)
            {
                return new(p, p.Name, NativeType(type), "")
                {
                    Buffered = true,
                    ManagedObjectType = IsManagedObjectType(target) ? target : null
                };
            }
            if (WeakTarget(type) is { } weak)
            {
                return new(p, p.Name, $"TWeakObjectPtr<{weak.Name}>", "")
                {
                    Buffered = true,
                    ManagedObjectType = IsManagedObjectType(weak) ? weak : null
                };
            }
            if (type == typeof(int[]))
            {
                return new(p, p.Name, "TArray<int32>", "") { Buffered = true };
            }
            if (UsesContainer(type))
            {
                var container = DescribeContainer(type, true, new NullabilityInfoContext().Create(p));
                return new(p, p.Name, container.NativeType, "")
                {
                    Buffered = true,
                    ManagedObjectType = container.ManagedObjectType,
                    Enumeration = container.Enumeration == null ? null : DescribeEnum(container.Enumeration),
                    Structure = container.Structure == null ? null : DescribeStruct(container.Structure)
                };
            }
            if (type == typeof(Dictionary<int, int>) || type == typeof(HashSet<int>))
            {
                if (new NullabilityInfoContext().Create(p).ReadState == NullabilityState.Nullable)
                {
                    throw new InvalidDataException($"Expected a non-null collection on {p.DeclaringType?.Name}.{p.Name}.");
                }
                return new(p, p.Name, NativeType(type), "") { Buffered = true };
            }
            if (type == typeof(AActor))
            {
                return new(p, p.Name, "TObjectPtr<AActor>", "nullptr") { Buffered = true };
            }
            if (type == typeof(UObject) || IsManagedObjectType(type))
            {
                var nullability = new NullabilityInfoContext().Create(p);
                if (nullability.ReadState != NullabilityState.Nullable || nullability.WriteState != NullabilityState.Nullable)
                {
                    throw new InvalidDataException($"Expected {type.Name}? on {p.DeclaringType?.Name}.{p.Name}.");
                }
                return new(p, p.Name, $"TObjectPtr<{type.Name}>", "nullptr")
                {
                    Buffered = true,
                    ManagedObjectType = type == typeof(UObject) ? null : type
                };
            }
            var element = StructElement(type);
            if (element != null || IsNativeStructArray(type))
            {
                if (type.IsArray && new NullabilityInfoContext().Create(p).ReadState == NullabilityState.Nullable)
                {
                    throw new InvalidDataException($"Expected a non-null struct array on {p.DeclaringType?.Name}.{p.Name}.");
                }
                return new(p, p.Name, NativeType(type), "")
                {
                    Buffered = true, Structure = element == null ? null : DescribeStruct(element)
                };
            }
        }
        if (value?.GetType() == p.PropertyType)
        {
            if (value is int number)
            {
                return new(p, p.Name, "int32", number.ToString(CultureInfo.InvariantCulture));
            }
            if (value is bool enabled)
            {
                return new(p, "b" + p.Name, "bool", enabled ? "true" : "false");
            }
            if (value is float scale && float.IsFinite(scale))
            {
                string literal = scale.ToString("R", CultureInfo.InvariantCulture);
                if (!literal.Contains('.') && !literal.Contains('E'))
                {
                    literal += ".0";
                }
                return new(p, p.Name, "float", literal + "f");
            }
            if (value is double real && double.IsFinite(real))
            {
                string literal = real.ToString("R", CultureInfo.InvariantCulture);
                if (!literal.Contains('.') && !literal.Contains('E')) literal += ".0";
                // WriteScriptValue is limited to 32 bits. Live doubles use the typed transfer slot.
                return new(p, p.Name, "double", literal) { Buffered = attribute.IsLive };
            }
        }
        throw new InvalidDataException($"Unsupported type or mismatched default for {p.DeclaringType?.Name}.{p.Name}.");
    }

    internal static ScriptEnum DescribeEnum(Type type)
    {
        if (!type.IsEnum || !type.IsPublic || !type.IsDefined(typeof(UEnumAttribute), false) ||
            type.GetEnumUnderlyingType() != typeof(byte) || type.Name.Length < 2 || type.Name[0] != 'E' || !IsEnumIdentifier(type.Name))
        {
            throw new InvalidDataException($"Expected a public [UEnum] with an E-prefixed name and byte storage: {type}.");
        }
        var names = type.GetEnumNames();
        var values = (byte[])type.GetEnumValuesAsUnderlyingType();
        if (values.Length == 0 || values[0] != 0)
        {
            throw new InvalidDataException($"{type.Name} must define a zero value.");
        }
        var entries = new (string Name, byte Value)[values.Length];
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        for (int i = 0; i < values.Length; i++)
        {
            string name = names[i];
            // UHT appends a hidden maximum sentinel. FName also folds case.
            if (!IsEnumIdentifier(name) || !seen.Add(name) || name.Equals("MAX", StringComparison.OrdinalIgnoreCase) ||
                name.EndsWith("_MAX", StringComparison.OrdinalIgnoreCase) || values[i] == byte.MaxValue ||
                (i > 0 && values[i] == values[i - 1]))
            {
                throw new InvalidDataException($"Invalid or duplicate UE enum entry {type.Name}.{name} = {values[i]}.");
            }
            entries[i] = (name, values[i]);
        }
        return new(type, entries);
    }

    private static bool IsEnumIdentifier(string name)
    {
        return IsIdentifier(name) && !name.Contains("__", StringComparison.Ordinal) && !ReservedEnumNames.Contains(name);
    }
}
