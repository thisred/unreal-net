using Microsoft.CodeAnalysis;

namespace Orbit.BehaviorGenerator;

public sealed partial class BehaviorGenerator
{
    private const string ContainerCodecs = "global::Orbit.Bindings.ScriptContainers.";
    private static readonly DiagnosticDescriptor RenamedView = new(
        "ORBIT002", "Container accessor renamed", "{0} already exists. Use {1} for direct access to {2}.",
        "Orbit", DiagnosticSeverity.Info, true);

    private static string LiveName(SourceProductionContext context, IPropertySymbol property)
    {
        bool IsUsed(string candidate)
        {
            for (var owner = property.ContainingType; owner != null; owner = owner.BaseType)
            {
                if (candidate == owner.Name || !owner.GetMembers(candidate).IsEmpty)
                {
                    return true;
                }
            }
            return false;
        }

        string preferred = property.Name + "Live";
        if (!IsUsed(preferred))
        {
            return preferred;
        }
        string name = preferred + "View";
        for (int i = 2; IsUsed(name); i++)
        {
            name = preferred + "View" + i;
        }
        context.ReportDiagnostic(Diagnostic.Create(RenamedView, property.Locations.FirstOrDefault(), preferred, name, property.Name));
        return name;
    }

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
        string? codec = ContainerSignature(type, live: false);
        return codec == null ? null : $"Container<{TypeName(type)}, {ContainerCodecs}{codec}>";
    }

    private static string? ContainerSignature(ITypeSymbol type, bool live)
    {
        if (type is IArrayTypeSymbol { IsSZArray: true } array)
        {
            string? codec = live ? MapValueCodec(array.ElementType) : ReferenceCodec(array.ElementType);
            return codec == null ? null : $"{(live ? "Array" : "References")}<{TypeName(array.ElementType)}, {codec}>";
        }
        if (type is INamedTypeSymbol { IsGenericType: true } generic &&
            generic.ContainingNamespace.ToDisplayString() == "System.Collections.Generic")
        {
            if (generic.Name == "HashSet" && generic.TypeArguments is [var element] &&
                (live && element.SpecialType == SpecialType.System_Int32 ? ContainerCodecs + "Integer" :
                    KeyCodec(element) ?? ReferenceCodec(element)) is { } itemCodec)
            {
                return $"Set<{TypeName(element)}, {itemCodec}>";
            }
            if (generic.Name == "Dictionary" && generic.TypeArguments is [var key, var value] &&
                (key.SpecialType == SpecialType.System_Int32 ? ContainerCodecs + "Integer" : KeyCodec(key)) is { } keyCodec &&
                MapValueCodec(value) is { } valueCodec)
            {
                return $"Map<{TypeName(key)}, {TypeName(value)}, {keyCodec}, {valueCodec}>";
            }
        }
        return null;
    }
}
