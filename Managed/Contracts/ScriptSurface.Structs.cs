using System.Reflection;
using System.Runtime.CompilerServices;
using System.Text;
using Orbit.Bindings;

namespace Orbit.Contracts;

internal sealed record ScriptStructField(string Name, string Type, ScriptStruct? Structure, ScriptEnum? Enumeration,
    Type? ManagedObjectType, string? FormerName);

internal sealed record ScriptStruct(Type Type, ScriptStructField[] Fields, int Depth, string? FormerName)
{
    internal bool IsTableRow => Type.GetCustomAttribute<UStructAttribute>()?.DataTableRow == true;
    internal string EditorName => FormerName ?? Type.Name;
}

internal sealed partial class ScriptSurface
{
    private static readonly HashSet<string> ReservedStructNames = new(StringComparer.OrdinalIgnoreCase)
    {
        "FVector", "FRotator", "FTransform", "FLinearColor", "FString", "FName", "FText", "FGameplayTag", "FOrbitComponentReference",
        "FTableRowBase"
    };

    // Native structs already have UE type descriptors. Names and texts use dedicated scalar properties.
    private static bool IsNativeStruct(Type type) => type == typeof(FRotator) || type == typeof(FTransform) ||
        type == typeof(FLinearColor) || type == typeof(FGameplayTag);

    private static bool IsNativeText(Type type) => type == typeof(FName) || type == typeof(FText);

    internal static bool IsNativeStructArray(Type type) => type.IsSZArray && IsNativeStruct(type.GetElementType()!);

    internal static string? NativeDefault(string name) => name switch
    {
        "FVector" => "FVector::ZeroVector",
        "FRotator" => "FRotator::ZeroRotator",
        "FTransform" => "FTransform::Identity",
        "FLinearColor" => "FLinearColor::Transparent",
        "FName" => "NAME_None",
        "FText" => "FText::GetEmpty()",
        "FGameplayTag" => "FGameplayTag()",
        _ => null
    };

    private static string? ReadFormerName(MemberInfo member)
    {
        if (member.GetCustomAttribute<FormerlySerializedAsAttribute>(false) is not { } marker) return null;
        string name = marker.Name;
        if (string.IsNullOrEmpty(name) || name.Length >= 1024 - 128 || !IsEnumIdentifier(name) ||
            name.Equals("None", StringComparison.OrdinalIgnoreCase) ||
            name.Equals(member.Name, StringComparison.OrdinalIgnoreCase) ||
            member is Type && (name.Length < 2 || name[0] != 'F' || ReservedStructNames.Contains(name)))
        {
            string target = member is Type type ? type.Name : $"{member.DeclaringType!.Name}.{member.Name}";
            throw new InvalidDataException($"Invalid [FormerlySerializedAs] name on {target}. Use a distinct, valid old C# identifier.");
        }
        return name;
    }

    internal static Type? StructElement(Type type)
    {
        if (type.IsByRef)
        {
            type = type.GetElementType()!;
        }
        var element = type.IsSZArray ? type.GetElementType()! : type;
        return element.IsDefined(typeof(UStructAttribute), false) ? element : null;
    }

    private void AppendStruct(StringBuilder shape, ScriptStruct structure)
    {
        Structures.TryAdd(structure.Type, structure);
        if (structure.FormerName != null) shape.Append("|formerStruct:").Append(structure.FormerName);
        foreach (var member in structure.Fields)
        {
            shape.Append(':').Append(member.Name).Append('=').Append(member.Type);
            if (member.FormerName != null) shape.Append("|formerName:").Append(member.FormerName);
            AppendObjectReference(shape, member.ManagedObjectType);
            if (member.Structure is { } nested)
            {
                shape.Append('{');
                AppendStruct(shape, nested);
                shape.Append('}');
            }
            if (member.Enumeration is { } enumeration)
            {
                Enumerations.TryAdd(enumeration.Type, enumeration);
                shape.Append('[');
                AppendEnum(shape, enumeration);
                shape.Append(']');
            }
        }
    }

    internal static List<ScriptStruct> OrderedStructures(IEnumerable<ScriptStruct> structures, bool editor = false)
    {
        var ordered = new List<ScriptStruct>();
        var visited = new HashSet<Type>();
        foreach (var structure in structures.OrderBy(s => editor ? s.EditorName : s.Type.Name, StringComparer.Ordinal))
        {
            Visit(structure);
        }
        return ordered;

        void Visit(ScriptStruct structure)
        {
            if (!visited.Add(structure.Type))
            {
                return;
            }
            foreach (var member in structure.Fields)
            {
                if (member.Structure != null)
                {
                    Visit(member.Structure);
                }
            }
            ordered.Add(structure);
        }
    }

    internal static ScriptStruct DescribeStruct(Type type)
    {
        return DescribeStruct(type, [], []);
    }

    private static ScriptStruct DescribeStruct(Type type, HashSet<Type> ancestors, Dictionary<Type, ScriptStruct> cache)
    {
        const int maxDepth = 16;
        if (cache.TryGetValue(type, out var existing) && ancestors.Count + existing.Depth <= maxDepth)
        {
            return existing;
        }
        if (existing != null || ancestors.Count >= maxDepth || !ancestors.Add(type))
        {
            throw new InvalidDataException($"A [UStruct] must be acyclic and at most {maxDepth} levels deep: {type}.");
        }
        if (!type.IsDefined(typeof(UStructAttribute), false) || !type.IsValueType || type.IsEnum ||
            !type.IsPublic || type.IsGenericType || type.IsByRefLike || type.IsExplicitLayout ||
            type.Name.Length < 2 || type.Name[0] != 'F' || !IsEnumIdentifier(type.Name) ||
            ReservedStructNames.Contains(type.Name))
        {
            throw new InvalidDataException($"Expected a public, non-generic [UStruct] with an F-prefixed name: {type}.");
        }

        const BindingFlags flags = BindingFlags.DeclaredOnly | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance;
        var members = type.GetProperties(flags).OrderBy(p => p.Name, StringComparer.Ordinal).ToArray();
        if (members.Length == 0 || type.GetFields(flags).Length != members.Length ||
            type.GetProperties(flags | BindingFlags.Static).Any(p => p.IsDefined(typeof(DefaultComponentAttribute)) ||
                p.GetMethod?.IsStatic == true && (p.IsDefined(typeof(FormerlySerializedAsAttribute)) ||
                    p.IsDefined(typeof(UPropertyAttribute)))) ||
            type.GetMethods(flags | BindingFlags.Static).Any(m => m.IsDefined(typeof(UFunctionAttribute))))
        {
            throw new InvalidDataException($"Expected only [UProperty] instance data on {type.Name}.");
        }

        string? formerName = ReadFormerName(type);
        var fields = new ScriptStructField[members.Length];
        int depth = 1;
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "StaticStruct", "GENERATED_BODY", type.Name };
        var nullability = new NullabilityInfoContext();
        for (int i = 0; i < members.Length; i++)
        {
            var member = members[i];
            var backing = type.GetField($"<{member.Name}>k__BackingField", flags);
            if (member.GetCustomAttributes<UPropertyAttribute>().ToArray() is not [{ DefaultValue: null } options] ||
                member.GetMethod is not { IsPublic: true } || member.SetMethod is not { IsPublic: true } ||
                member.SetMethod.ReturnParameter.GetRequiredCustomModifiers().Contains(typeof(IsExternalInit)) ||
                member.GetIndexParameters().Length != 0 || backing?.FieldType != member.PropertyType ||
                !backing.IsDefined(typeof(CompilerGeneratedAttribute)) ||
                !member.GetMethod.IsDefined(typeof(CompilerGeneratedAttribute)) ||
                !member.SetMethod.IsDefined(typeof(CompilerGeneratedAttribute)))
            {
                throw new InvalidDataException($"Expected a public [UProperty] auto-property with get and set on {type.Name}.{member.Name}.");
            }
            if (options.HasMetadata)
                throw new InvalidDataException($"Editor metadata requires a class property, not a [UStruct] member: {type.Name}.{member.Name}.");
            if (options.IsReplicated || options.Condition != LifetimeCondition.None || options.FastArrayKey != null)
                throw new InvalidDataException($"Replication requires a [UClass] Actor property, component or UObject subobject: {type.Name}.{member.Name}.");
            CheckName(names, member.Name);
            var value = member.PropertyType;
            bool reference = IsReference(value);
            var info = value.IsClass ? nullability.Create(member) : null;
            var container = UsesContainer(value) ? DescribeContainer(value, true, info) : null;
            var structure = container?.Structure ?? StructElement(value);
            var enumeration = container?.Enumeration ?? (value.IsEnum ? value : null);
            bool supported = reference || value.IsEnum || structure != null || container != null ||
                value == typeof(int) || value == typeof(float) || value == typeof(bool) ||
                value == typeof(string) || value == typeof(FVector) || IsNativeText(value) ||
                IsNativeStruct(value) || IsNativeStructArray(value) ||
                value == typeof(int[]) ||
                value == typeof(Dictionary<int, int>) || value == typeof(HashSet<int>);
            if (reference && info is not { ReadState: NullabilityState.Nullable, WriteState: NullabilityState.Nullable })
                throw new InvalidDataException($"Expected {value.Name}? on {type.Name}.{member.Name}.");
            if (!supported || !reference && info?.ReadState == NullabilityState.Nullable)
            {
                throw new InvalidDataException($"Unsupported [UStruct] member type on {type.Name}.{member.Name}.");
            }
            ScriptStruct? nested = null;
            if (structure != null)
            {
                nested = DescribeStruct(structure, ancestors, cache);
                depth = Math.Max(depth, nested.Depth + 1);
            }
            string nativeType = reference ? $"TObjectPtr<{value.Name}>" : container?.NativeType ?? NativeType(value);
            fields[i] = new ScriptStructField(member.Name, nativeType, nested,
                enumeration == null ? null : DescribeEnum(enumeration),
                IsManagedObjectType(value) ? value : container?.ManagedObjectType, ReadFormerName(member));
        }
        foreach (var field in fields)
            if (field.FormerName != null && !names.Add(field.FormerName))
                throw new InvalidDataException($"Conflicting former struct member '{field.FormerName}' on {type.Name}.{field.Name}.");
        ancestors.Remove(type);
        var result = new ScriptStruct(type, fields, depth, formerName);
        cache.Add(type, result);
        return result;
    }
}
