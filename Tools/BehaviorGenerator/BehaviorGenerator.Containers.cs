using Microsoft.CodeAnalysis;

namespace Orbit.BehaviorGenerator;

public sealed partial class BehaviorGenerator
{
    private const string ContainerCodecs = "global::Orbit.Bindings.ScriptContainers.";

    private static string? ReferenceCodec(ITypeSymbol type)
    {
        if (type.NullableAnnotation != NullableAnnotation.Annotated)
        {
            return null;
        }
        return type.WithNullableAnnotation(NullableAnnotation.NotAnnotated).ToDisplayString() switch
        {
            "Orbit.Bindings.UObject" => ContainerCodecs + "ObjectReference",
            "Orbit.Bindings.AActor" => ContainerCodecs + "ActorReference",
            _ => null
        };
    }

    private static string? KeyCodec(ITypeSymbol type)
    {
        if (type.NullableAnnotation == NullableAnnotation.Annotated)
        {
            return null;
        }
        if (type.SpecialType == SpecialType.System_String)
        {
            return ContainerCodecs + "Text";
        }
        if (type.TypeKind == TypeKind.Enum && Accessor(type) == "EnumByte")
        {
            return $"{ContainerCodecs}Enumeration<{TypeName(type)}>";
        }
        return null;
    }

    private static string? MapValueCodec(ITypeSymbol type)
    {
        if (type.SpecialType == SpecialType.System_Int32)
        {
            return ContainerCodecs + "Integer";
        }
        if (type.TypeKind == TypeKind.Struct && StructAccessor(type) != null)
        {
            return $"{ContainerCodecs}Structure<{TypeName(type)}, global::{NamespacePrefix(type)}__OrbitCodec_{type.Name}>";
        }
        return ReferenceCodec(type);
    }

    private static string? ContainerAccessor(ITypeSymbol type)
    {
        string? codec = null;
        if (type is IArrayTypeSymbol { IsSZArray: true } array && ReferenceCodec(array.ElementType) is { } reference)
        {
            codec = $"References<{TypeName(array.ElementType)}, {reference}>";
        }
        if (type is INamedTypeSymbol { IsGenericType: true } generic &&
            generic.ContainingNamespace.ToDisplayString() == "System.Collections.Generic")
        {
            if (generic.Name == "HashSet" && generic.TypeArguments is [var element] &&
                (KeyCodec(element) ?? ReferenceCodec(element)) is { } itemCodec)
            {
                codec = $"Set<{TypeName(element)}, {itemCodec}>";
            }
            if (generic.Name == "Dictionary" && generic.TypeArguments is [var key, var value] &&
                (key.SpecialType == SpecialType.System_Int32 ? ContainerCodecs + "Integer" : KeyCodec(key)) is { } keyCodec &&
                MapValueCodec(value) is { } valueCodec)
            {
                codec = $"Map<{TypeName(key)}, {TypeName(value)}, {keyCodec}, {valueCodec}>";
            }
        }
        return codec == null ? null : $"Container<{TypeName(type)}, {ContainerCodecs}{codec}>";
    }
}
