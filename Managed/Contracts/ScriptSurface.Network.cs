using System.Reflection;
using Orbit.Bindings;

namespace Orbit.Contracts;

internal sealed partial class ScriptSurface
{
    // A parent registers its own lifetime properties and enables replication in
    // its constructor. Only declarations introduced by this class need emitting.
    internal bool DeclaresNetworking { get; private set; }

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

    private void ValidateRpc(MethodInfo method)
    {
        string member = $"{method.DeclaringType!.Name}.{method.Name}";
        if (!IsActor)
            throw new InvalidDataException($"RPC requires a [UClass] Actor: {member}.");
        if (!method.IsPublic || method.IsStatic || method.ReturnType != typeof(void) ||
            !method.IsDefined(typeof(GeneratedBindingAttribute)))
            throw new InvalidDataException($"Expected a public partial void RPC: {member}.");
        foreach (var parameter in method.GetParameters())
            if (!IsNetworkValue(parameter.ParameterType) || parameter.IsIn || parameter.IsOut || parameter.IsOptional ||
                parameter.IsDefined(typeof(ParamArrayAttribute)))
                throw new InvalidDataException($"Unsupported RPC parameter {member}.{parameter.Name}. Use value parameters without ref/out or defaults.");
        DeclaresNetworking = true;
    }

    private void ValidateReplication(PropertyInfo property, UPropertyAttribute attribute)
    {
        string member = $"{property.DeclaringType!.Name}.{property.Name}";
        if (!IsActor)
            throw new InvalidDataException($"Replication requires a [UClass] Actor property: {member}.");
        if (attribute.Replicated && attribute.ReplicatedUsing != null)
            throw new InvalidDataException($"Choose Replicated or ReplicatedUsing on {member}.");
        if (!IsNetworkValue(property.PropertyType))
            throw new InvalidDataException($"Unsupported replicated property type {property.PropertyType} on {member}.");
        DeclaresNetworking = true;
    }

    private void ValidateRepNotifies(Type type)
    {
        foreach (var field in Properties.Skip(InheritedPropertyCount))
        {
            if (field.ReplicatedUsing is not { } notify) continue;
            // The generator emits a special pre-binding callback on the declaring
            // class. Match a validated UE function name before writing it to UHT.
            var method = Functions.Find(m => m.DeclaringType == type && m.Name == notify);
            if (method == null || KindOf(method) != FunctionKind.Callable ||
                method.ReturnType != typeof(void) || method.GetParameters().Length != 0)
                throw new InvalidDataException($"ReplicatedUsing requires a parameterless [UFunction] returning void on the same class: {type.Name}.{field.Property.Name}.");
        }
    }
}
