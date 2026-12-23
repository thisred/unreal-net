using System.Reflection;
using System.Runtime.CompilerServices;
using System.Text;
using Orbit.Bindings;

namespace Orbit.Contracts;

internal sealed record ScriptStruct(Type Type, (string Name, string Type)[] Fields);

internal sealed partial class ScriptSurface
{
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
        foreach (var member in structure.Fields)
        {
            shape.Append(':').Append(member.Name).Append('=').Append(member.Type);
        }
    }

    internal static ScriptStruct DescribeStruct(Type type)
    {
        if (!type.IsDefined(typeof(UStructAttribute), false) || !type.IsValueType || type.IsEnum ||
            !type.IsPublic || type.IsGenericType || type.IsByRefLike || type.IsExplicitLayout ||
            type.Name.Length < 2 || type.Name[0] != 'F' || !IsEnumIdentifier(type.Name) ||
            type.Name is "FVector" or "FString" or "FName" or "FText" or "FOrbitComponentReference")
        {
            throw new InvalidDataException($"Expected a public, non-generic [UStruct] with an F-prefixed name: {type}.");
        }

        const BindingFlags flags = BindingFlags.DeclaredOnly | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance;
        var members = type.GetProperties(flags).OrderBy(p => p.Name, StringComparer.Ordinal).ToArray();
        if (members.Length == 0 || type.GetFields(flags).Length != members.Length ||
            type.GetProperties(flags | BindingFlags.Static).Any(p => p.GetMethod?.IsStatic == true && p.IsDefined(typeof(UPropertyAttribute))) ||
            type.GetMethods(flags | BindingFlags.Static).Any(m => m.IsDefined(typeof(UFunctionAttribute))))
        {
            throw new InvalidDataException($"Expected only [UProperty] instance data on {type.Name}.");
        }

        var fields = new (string Name, string Type)[members.Length];
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "StaticStruct", "GENERATED_BODY", type.Name };
        var nullability = new NullabilityInfoContext();
        for (int i = 0; i < members.Length; i++)
        {
            var member = members[i];
            var backing = type.GetField($"<{member.Name}>k__BackingField", flags);
            if (member.GetCustomAttributes<UPropertyAttribute>().ToArray() is not [{ DefaultValue: null }] ||
                member.GetMethod is not { IsPublic: true } || member.SetMethod is not { IsPublic: true } ||
                member.SetMethod.ReturnParameter.GetRequiredCustomModifiers().Contains(typeof(IsExternalInit)) ||
                member.GetIndexParameters().Length != 0 || backing?.FieldType != member.PropertyType ||
                !backing.IsDefined(typeof(CompilerGeneratedAttribute)) ||
                !member.GetMethod.IsDefined(typeof(CompilerGeneratedAttribute)) ||
                !member.SetMethod.IsDefined(typeof(CompilerGeneratedAttribute)))
            {
                throw new InvalidDataException($"Expected a public [UProperty] auto-property with get and set on {type.Name}.{member.Name}.");
            }
            CheckName(names, member.Name);
            var value = member.PropertyType;
            if (value != typeof(int) && value != typeof(float) && value != typeof(bool) &&
                value != typeof(string) && value != typeof(FVector) && value != typeof(int[]) ||
                value.IsClass && nullability.Create(member).ReadState == NullabilityState.Nullable)
            {
                throw new InvalidDataException($"Unsupported [UStruct] member type on {type.Name}.{member.Name}.");
            }
            fields[i] = (member.Name, NativeType(value));
        }
        return new(type, fields);
    }
}
