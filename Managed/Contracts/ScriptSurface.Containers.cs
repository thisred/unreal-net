using System.Reflection;
using Orbit.Bindings;

namespace Orbit.Contracts;

internal sealed record ScriptContainer(string NativeType, Type? Structure, Type? Enumeration, Type? ManagedObjectType);

internal sealed partial class ScriptSurface
{
    internal static bool UsesContainer(Type type)
    {
        if (type.IsByRef)
        {
            type = type.GetElementType()!;
        }
        if (type.IsSZArray)
        {
            return IsReference(type.GetElementType()!) || IsNativeText(type.GetElementType()!);
        }
        if (!type.IsGenericType || type == typeof(Dictionary<int, int>) || type == typeof(HashSet<int>))
        {
            return false;
        }
        var generic = type.GetGenericTypeDefinition();
        return generic == typeof(Dictionary<,>) || generic == typeof(HashSet<>);
    }

    private static bool IsReference(Type type)
    {
        return type == typeof(AActor) || type == typeof(UObject) || IsManagedObjectType(type);
    }

    private static ScriptContainer DescribeContainer(Type type, bool property, NullabilityInfo? metadata = null)
    {
        if (metadata?.ReadState == NullabilityState.Nullable)
        {
            throw new InvalidDataException($"Expected a non-null collection of type {type}.");
        }

        string Element(Type element, NullabilityInfo? info)
        {
            bool reference = IsReference(element);
            if (info != null && (info.ReadState == NullabilityState.Nullable) != reference)
            {
                throw new InvalidDataException($"Expected non-null strings and nullable object elements in {type}.");
            }
            return property && reference ? $"TObjectPtr<{element.Name}>" : NativeType(element);
        }

        static Type? Target(Type element) => IsManagedObjectType(element) ? element : null;

        if (type.IsSZArray)
        {
            var element = type.GetElementType()!;
            return new($"TArray<{Element(element, metadata?.ElementType)}>", null, null, Target(element));
        }
        var arguments = type.GetGenericArguments();
        var key = arguments[0];
        Type? enumeration = key.IsEnum ? key : null;
        bool namedKey = key == typeof(string) || key == typeof(FName) || key == typeof(FGameplayTag) || key.IsEnum;
        if (arguments.Length == 1 && (namedKey || IsReference(key)))
        {
            return new($"TSet<{Element(key, metadata?.GenericTypeArguments[0])}>", null, enumeration, Target(key));
        }
        if (arguments.Length == 2 && (key == typeof(int) || namedKey))
        {
            var value = arguments[1];
            Type? structure = value.IsDefined(typeof(UStructAttribute), false) ? value : null;
            if (value == typeof(int) || structure != null || IsNativeStruct(value) || IsNativeText(value) || IsReference(value))
            {
                string first = Element(key, metadata?.GenericTypeArguments[0]);
                string second = Element(value, metadata?.GenericTypeArguments[1]);
                return new($"TMap<{first},{second}>", structure, enumeration, Target(value));
            }
        }
        throw new InvalidDataException($"Unsupported Blueprint argument or return type {type}.");
    }
}
