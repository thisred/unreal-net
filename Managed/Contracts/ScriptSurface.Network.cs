using System.Reflection;
using Orbit.Bindings;

namespace Orbit.Contracts;

internal sealed partial class ScriptSurface
{
    // A parent registers its own lifetime properties and enables replication in
    // its constructor. Only declarations introduced by this class need emitting.
    internal bool DeclaresNetworking { get; private set; }
    // The Blueprint route currently supports Actor replication with lifetime conditions,
    // no-argument notifications and Actor RPCs. Keep richer contracts in UHT.
    internal bool RequiresNativeNetworking { get; private set; }

    internal static bool IsRpc(FunctionKind kind) =>
        kind is FunctionKind.Server or FunctionKind.Client or FunctionKind.NetMulticast;

    internal static bool IsNativeEvent(FunctionKind kind) =>
        kind == FunctionKind.BlueprintNativeEvent || IsRpc(kind);

    internal static bool IsReliable(MethodInfo method) => method.GetCustomAttribute<UFunctionAttribute>()!.Reliable;

    private static FunctionKind RpcKind(MethodInfo method, UFunctionAttribute attribute)
    {
        int modes = (attribute.Server ? 1 : 0) + (attribute.Client ? 1 : 0) + (attribute.NetMulticast ? 1 : 0);
        if (modes != 1 || attribute.BlueprintNativeEvent || attribute.BlueprintImplementableEvent || attribute is UDelegateAttribute)
            throw new InvalidDataException($"RPC requires exactly one of Server, Client or NetMulticast and no Blueprint event or delegate flags: {method.DeclaringType!.Name}.{method.Name}.");
        return attribute.Server ? FunctionKind.Server : attribute.Client ? FunctionKind.Client : FunctionKind.NetMulticast;
    }

    // Limit both RPC parameters and replicated fields to types supported by UE
    // networking and the existing value/handle bridge. In particular TMap and
    // TSet are valid for local calls but have no UE property replication codec.
    private static bool IsNetworkValue(Type type) =>
        type == typeof(int) || type == typeof(float) || type == typeof(bool) || type == typeof(string) ||
        type == typeof(FVector) || type == typeof(int[]) || type.IsEnum || type.IsAssignableTo(typeof(AActor));

    private static bool IsSubobjectClass(Type type)
    {
        // UObject-derived engine roots (widgets, save games, subsystems, etc.)
        // have their own lifetime and cannot be registered as managed subobjects.
        if (!type.IsSubclassOf(typeof(UObject))) return false;
        for (; type != typeof(UObject); type = type.BaseType!)
            if (!type.IsDefined(typeof(UClassAttribute), false)) return false;
        return true;
    }

    private static bool HasReplicatedProperty(Type type) =>
        type.GetProperties(BindingFlags.Instance | BindingFlags.Public)
            .Any(p => p.GetCustomAttributes<UPropertyAttribute>().Any(a => a.IsReplicated));

    private static bool HasComponentNetworking(Type type) =>
        HasReplicatedProperty(type) || type.GetMethods(BindingFlags.Instance | BindingFlags.Public)
            .Any(m => m.GetCustomAttributes<UFunctionAttribute>().Any(a => a.Server || a.Client || a.NetMulticast));

    private void ValidateRpc(MethodInfo method)
    {
        string member = $"{method.DeclaringType!.Name}.{method.Name}";
        if (!IsActor && !IsComponent)
            throw new InvalidDataException($"RPC requires a [UClass] Actor or component: {member}.");
        if (!method.IsPublic || method.IsStatic || method.ReturnType != typeof(void) ||
            !method.IsDefined(typeof(GeneratedBindingAttribute)))
            throw new InvalidDataException($"Expected a public partial void RPC: {member}.");
        foreach (var parameter in method.GetParameters())
            if (!IsNetworkValue(parameter.ParameterType) || parameter.IsIn || parameter.IsOut || parameter.IsOptional ||
                parameter.IsDefined(typeof(ParamArrayAttribute)))
                throw new InvalidDataException($"Unsupported RPC parameter {member}.{parameter.Name}. Use value parameters without ref/out or defaults.");
        DeclaresNetworking = true;
        RequiresNativeNetworking |= IsComponent;
    }

    private void ValidateReplication(PropertyInfo property, UPropertyAttribute attribute)
    {
        string member = $"{property.DeclaringType!.Name}.{property.Name}";
        if (!IsActor && !IsComponent && !(IsObject && IsSubobjectClass(property.DeclaringType!)))
            throw new InvalidDataException($"Replication requires a [UClass] Actor property, component or UObject subobject: {member}.");
        if (!attribute.IsReplicated || !Enum.IsDefined(attribute.Condition))
            throw new InvalidDataException($"Expected a valid LifetimeCondition with Replicated or ReplicatedUsing on {member}.");
        if (attribute.Replicated && attribute.ReplicatedUsing != null)
            throw new InvalidDataException($"Choose Replicated or ReplicatedUsing on {member}.");
        bool subobject = !IsObject && IsSubobjectClass(property.PropertyType) && HasReplicatedProperty(property.PropertyType);
        var element = StructElement(property.PropertyType);
        if (element != null)
        {
            // Only fields with a supported UE net layout can be nested in a replicated value.
            static bool Safe(ScriptStruct value) => value.Fields.All(f => f.Structure is { } child
                ? !f.Type.StartsWith("TArray<", StringComparison.Ordinal) && Safe(child)
                : f.Enumeration != null || f.Type is "int32" or "float" or "bool" or "FString" or "FName" or "FVector" or "FRotator" or "FGameplayTag");
            if (!Safe(DescribeStruct(element)))
                throw new InvalidDataException($"Unsupported nested network field in {member}.");
            RequiresNativeNetworking = true;
        }
        if (attribute.FastArrayKey is { } key && (!IsActor || element == null || !property.PropertyType.IsSZArray ||
            attribute.BlueprintReadWrite || attribute.VisibleInstanceOnly || attribute.ReplicatedUsing != null ||
            !DescribeStruct(element).Fields.Any(f => f.Name == key && f.Type == "int32")))
            throw new InvalidDataException($"FastArrayKey on {member} requires an Actor's Replicated [UStruct][] and an int key. Use C# snapshots without Blueprint or RepNotify access.");
        if (!IsNetworkValue(property.PropertyType) && !subobject && element == null)
            throw new InvalidDataException($"Unsupported replicated property type {property.PropertyType} on {member}.");
        DeclaresNetworking = true;
        RequiresNativeNetworking |= !IsActor || subobject;
    }

    private void ValidateRepNotifies(Type type)
    {
        foreach (var field in Properties.Skip(InheritedPropertyCount))
        {
            if (field.ReplicatedUsing is not { } notify) continue;
            // The generator emits a special pre-binding callback on the declaring
            // class. Match a validated UE function name before writing it to UHT.
            var method = Functions.Find(m => m.DeclaringType == type && m.Name == notify);
            if (method == null || KindOf(method) != FunctionKind.Callable || method.ReturnType != typeof(void) ||
                !MatchesRepNotify(method, field.Property))
                throw new InvalidDataException($"ReplicatedUsing requires a void [UFunction] on the same class with no arguments or one previous value of the exact property type: {type.Name}.{field.Property.Name}.");
            RequiresNativeNetworking |= method.GetParameters().Length != 0;
        }
    }

    private static bool MatchesRepNotify(MethodInfo method, PropertyInfo property)
    {
        var parameters = method.GetParameters();
        if (parameters.Length == 0) return true;
        if (parameters is not [var previous] || previous.ParameterType != property.PropertyType ||
            previous.IsIn || previous.IsOut || previous.IsOptional || previous.IsDefined(typeof(ParamArrayAttribute)))
            return false;
        if (!property.PropertyType.IsClass) return true;
        var nullability = new NullabilityInfoContext();
        return nullability.Create(previous).ReadState == nullability.Create(property).ReadState;
    }
}
