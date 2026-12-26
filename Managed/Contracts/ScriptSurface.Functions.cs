using System.Globalization;
using System.Reflection;
using System.Text;
using Orbit.Bindings;

namespace Orbit.Contracts;

internal sealed partial class ScriptSurface
{
    internal static (string Name, string Kind, bool Constant, int References, byte[] Signature)? Hook(MethodInfo method)
    {
        if (!method.IsVirtual || !method.Name.StartsWith("Override_", StringComparison.Ordinal)) return null;
        var root = method.GetBaseDefinition();
        if (root.DeclaringType?.Assembly != typeof(AActor).Assembly || root == method ||
            root.GetCustomAttribute<NativeHookAttribute>(false) is not { } hook) return null;
        return (hook.Name, hook.Kind, hook.Constant, hook.References, hook.Signature);
    }

    internal static bool ExposesCallStatus(MethodInfo method) =>
        method.GetCustomAttribute<UFunctionAttribute>()?.ExposeCallStatus == true;

    internal static bool UsesFrame(MethodInfo method)
    {
        if (Hook(method) != null) return true;
        var parameters = method.GetParameters();
        return method.ReturnType != typeof(int) && method.ReturnType != typeof(void) ||
            parameters.Length > 1 || parameters.Length == 1 && parameters[0].ParameterType != typeof(int);
    }

    private static Type? InterfaceTarget(Type type)
    {
        if (!type.IsGenericType || type.GetGenericTypeDefinition() != typeof(TScriptInterface<>)) return null;
        var contract = type.GenericTypeArguments[0];
        if (!contract.IsInterface || !contract.IsDefined(typeof(UInterfaceAttribute), false))
            throw new InvalidDataException($"TScriptInterface requires a [UInterface] target on {type}.");
        return contract;
    }

    internal static string NativeType(Type type)
    {
        if (type.IsByRef)
        {
            type = type.GetElementType()!;
        }
        if (type.IsEnum)
        {
            return type.Name;
        }
        if (type == typeof(void)) return "void";
        if (type == typeof(int)) return "int32";
        if (type == typeof(float)) return "float";
        if (type == typeof(double)) return "double";
        if (type == typeof(bool)) return "bool";
        if (type == typeof(string)) return "FString";
        if (type == typeof(int[])) return "TArray<int32>";
        if (type == typeof(Dictionary<int, int>)) return "TMap<int32,int32>";
        if (type == typeof(HashSet<int>)) return "TSet<int32>";
        if (type == typeof(FVector) || IsNativeText(type) || IsNativeStruct(type)) return type.Name;
        if (PointerTarget(type) is { } target) return $"{type.Name[..^2]}<{target.Name}>";
        if (IsNativeStructArray(type)) return $"TArray<{type.GetElementType()!.Name}>";
        if (InterfaceTarget(type) is { } contract) return $"TScriptInterface<{contract.Name}>";
        if (IsReference(type)) return type.Name + "*";
        if (UsesContainer(type)) return DescribeContainer(type, false).NativeType;
        if (StructElement(type) is { } element)
        {
            return type.IsArray ? $"TArray<{element.Name}>" : element.Name;
        }
        throw new InvalidDataException($"Unsupported Blueprint argument or return type {type}.");
    }

    private void AppendFunction(StringBuilder shape, MethodInfo method, NullabilityInfoContext nullability)
    {
        var parameters = method.GetParameters();
        var kind = KindOf(method);
        bool multicast = kind == FunctionKind.Delegate;
        if (!method.IsPublic || method.IsStatic || method.IsGenericMethod || method.IsSpecialName ||
            method.ReturnType.IsByRef || parameters.Length > (multicast ? 8 : 16) ||
            ((IsObject || IsInterface) && (method.Name.Length > 1023 || parameters.Any(p => p.IsOptional || p.IsDefined(typeof(ParamArrayAttribute))))))
        {
            throw new InvalidDataException($"Invalid Blueprint signature on {method.DeclaringType!.Name}.{method.Name}.");
        }

        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "ReturnValue" };
        if (ExposesCallStatus(method))
        {
            if (IsInterface || InterfaceMethods.ContainsKey(method.Name) ||
                Properties.Any(p => p.ReplicatedUsing == method.Name ||
                    p.Name.Equals("bCallSucceeded", StringComparison.OrdinalIgnoreCase)) ||
                BoundWidgets.Any(w => w.Property.Name.Equals("bCallSucceeded", StringComparison.OrdinalIgnoreCase)))
                throw new InvalidDataException($"ExposeCallStatus conflicts with an interface, RepNotify or bCallSucceeded on {method.Name}.");
            names.Add("bCallSucceeded");
            names.Add("CallSucceeded");
            shape.Append("|call-status");
        }
        foreach (var p in parameters)
        {
            string name = ParameterName(p);
            if (multicast && p.ParameterType == typeof(Dictionary<int, int>))
            {
                throw new InvalidDataException($"Wrap maps in a [UStruct] for Blueprint delegate {method.Name}.");
            }
            if (multicast && UsesContainer(p.ParameterType))
            {
                throw new InvalidDataException($"Wrap typed containers in a [UStruct] for Blueprint delegate {method.Name}.");
            }
            if (!IsEnumIdentifier(name) || !names.Add(name) ||
                ((IsObject || IsInterface) && (name.Length > 1023 || name is "CallScriptFunction" or "CallScriptFrame" or
                    "StaticClass" or "FOrbitCallFrame" or "MoveTemp")) ||
                (!multicast && (Properties.Any(field => field.Name.Equals(name, StringComparison.OrdinalIgnoreCase)) ||
                    BoundWidgets.Any(widget => widget.Property.Name.Equals(name, StringComparison.OrdinalIgnoreCase)))))
            {
                throw new InvalidDataException($"Invalid Blueprint parameter name '{name}' on {method.Name}.");
            }
            if (p.IsIn || p.IsOut && !p.ParameterType.IsByRef || multicast && p.ParameterType.IsByRef)
            {
                throw new InvalidDataException($"Invalid Blueprint parameter direction on {method.Name}.{name}.");
            }
        }
        if (Hook(method) is { } hook)
            shape.Append("|ue:").Append(hook.Kind).Append(':').Append(hook.Name).Append(':')
                .Append(hook.Constant).Append(':').Append(hook.References);
        shape.Append('|').Append(kind).Append(':');
        if (IsRpc(kind)) shape.Append(IsReliable(method) ? "reliable:" : "unreliable:");
        if (!UsesFrame(method))
        {
            // Keep the ABI of existing int-only scripts and Blueprint assets.
            shape.Append(method.ReturnType.Name).Append(':').Append(method.Name).Append('(')
                .Append(parameters.Length == 0 ? "" : ParameterName(parameters[0])).Append(')');
            return;
        }

        shape.Append("frame:");
        AppendType(shape, method.ReturnParameter, nullability);
        shape.Append(':').Append(method.Name).Append('(');
        foreach (var p in parameters)
        {
            shape.Append(p.IsOut ? "out:" : p.ParameterType.IsByRef ? "ref:" : "value:");
            AppendType(shape, p, nullability);
            shape.Append(':').Append(ParameterName(p)).Append(';');
        }
        shape.Append(')');
    }

    private void AppendType(StringBuilder shape, ParameterInfo p, NullabilityInfoContext nullability)
    {
        Type type = p.ParameterType.IsByRef ? p.ParameterType.GetElementType()! : p.ParameterType;
        shape.Append(NativeType(type));
        if (type.IsEnum)
        {
            if (!Enumerations.TryGetValue(type, out var enumeration))
            {
                enumeration = DescribeEnum(type);
                Enumerations.Add(type, enumeration);
            }
            AppendEnum(shape, enumeration);
        }
        else if (InterfaceTarget(type) is { } contract)
        {
            // Interface methods may accept their own contract. Record the reference without
            // recursively computing its schema. Implementations carry the actual pin schema.
            if (IsInterface)
            {
                InterfaceReferences.Add(contract);
                shape.Append('|').Append(contract.FullName);
            }
            else AppendInterface(shape, "interface-pin", contract);
        }
        else if (PointerTarget(type) is { } target)
        {
            if (IsManagedObjectType(target)) AppendObjectReference(shape, target);
        }
        else if (UsesContainer(type))
        {
            var container = DescribeContainer(type, false, nullability.Create(p));
            AppendObjectReference(shape, container.ManagedObjectType);
            if (container.Enumeration is { } key)
            {
                var enumeration = DescribeEnum(key);
                Enumerations.TryAdd(key, enumeration);
                AppendEnum(shape, enumeration);
            }
            if (container.Structure is { } value)
            {
                AppendStruct(shape, Structures.TryGetValue(value, out var structure) ? structure : DescribeStruct(value));
            }
        }
        else if (StructElement(type) is { } element)
        {
            if (type.IsArray && nullability.Create(p).ReadState == NullabilityState.Nullable)
            {
                throw new InvalidDataException($"Expected a non-null struct array on {p.Member.Name}.");
            }
            AppendStruct(shape, Structures.TryGetValue(element, out var structure) ? structure : DescribeStruct(element));
        }
        else if (type.IsClass)
        {
            bool nullable = nullability.Create(p).ReadState == NullabilityState.Nullable;
            if (nullable != IsReference(type))
            {
                throw new InvalidDataException($"Expected string, non-null collections or a nullable object reference on {p.Member.Name}.");
            }
            if (IsManagedObjectType(type)) AppendObjectReference(shape, type);
        }
    }

    private static void AppendEnum(StringBuilder shape, ScriptEnum enumeration)
    {
        foreach (var entry in enumeration.Entries)
        {
            shape.Append(':').Append(entry.Name).Append('=').Append(entry.Value.ToString(CultureInfo.InvariantCulture));
        }
    }
}
