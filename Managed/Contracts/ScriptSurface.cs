using System.Buffers.Binary;
using System.Globalization;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using Orbit.Bindings;

namespace Orbit.Contracts;

internal sealed record ScriptProperty(PropertyInfo Property, string Name, string NativeType, string Default);

internal sealed class ScriptSurface
{
    internal ulong Schema { get; }
    internal bool IsActor { get; }
    internal List<ScriptProperty> Properties { get; } = [];
    internal List<MethodInfo> Functions { get; } = [];

    internal ScriptSurface(Type type)
    {
        const BindingFlags flags = BindingFlags.Instance | BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic;
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "ScriptType", "SendScriptEvent", "ReadScriptValue", "CallScriptFunction", "BeginPlay", "EndPlay",
            "TickComponent", "BindRegisteredActor", "DetachActor", "ReadReference", "SetScriptType", "ScriptBridge"
        };
        IsActor = type.IsDefined(typeof(UClassAttribute), false);
        bool component = type.IsDefined(typeof(OrbitScriptAttribute), false);
        if (IsActor)
        {
            if (component || type.Name.Length < 2 || type.Name[0] != 'A' ||
                !(type.BaseType == typeof(AActor) ||
                    type.BaseType is { IsGenericType: true } parent && parent.GetGenericTypeDefinition() == typeof(AActor<>)))
            {
                throw new InvalidDataException($"[UClass] requires an A-prefixed class derived directly from AActor or AActor<TState>: {type}.");
            }
            foreach (var member in typeof(AActor).GetMembers(flags))
            {
                names.Add(member.Name);
            }
        }
        else if (type.IsAssignableTo(typeof(AActor)))
        {
            throw new InvalidDataException($"Missing [UClass] on {type.FullName}.");
        }
        foreach (var member in type.GetMembers(flags).OrderBy(m => m.Name, StringComparer.Ordinal))
        {
            if (member is PropertyInfo p && p.GetCustomAttribute<UPropertyAttribute>() is { } attr)
            {
                if (p.GetMethod is not { IsPublic: true, IsStatic: false } || p.SetMethod == null ||
                    p.GetIndexParameters().Length != 0)
                {
                    throw new InvalidDataException($"Expected readable and writable instance property {type.Name}.{p.Name}.");
                }
                var field = Describe(p, attr.DefaultValue);
                CheckName(names, field.Name);
                Properties.Add(field);
            }
            if (member is MethodInfo method && method.IsDefined(typeof(UFunctionAttribute)))
            {
                var parameters = method.GetParameters();
                if (!method.IsPublic || method.IsStatic || method.IsGenericMethod || method.ReturnType != typeof(int) ||
                    parameters.Length > 1 || parameters.Any(p => p.ParameterType != typeof(int)))
                {
                    throw new InvalidDataException($"Expected int {type.Name}.{method.Name}() or one int argument.");
                }
                CheckName(names, method.Name);
                if (parameters.Length == 1 && (!IsIdentifier(parameters[0].Name ?? "") ||
                    string.Equals(parameters[0].Name, "ReturnValue", StringComparison.OrdinalIgnoreCase)))
                {
                    throw new InvalidDataException($"Invalid Blueprint parameter name on {type.Name}.{method.Name}.");
                }
                Functions.Add(method);
            }
        }
        if (!IsActor && !component)
        {
            if (Properties.Count + Functions.Count != 0)
            {
                throw new InvalidDataException($"Missing [OrbitScript] on {type.FullName}.");
            }
            return;
        }
        if (!type.IsPublic || type.IsAbstract || type.IsGenericType || (!IsActor && !type.IsAssignableTo(typeof(ActorScript))) ||
            type.GetConstructor(Type.EmptyTypes) == null || !type.FullName!.Split('.').All(IsIdentifier))
        {
            throw new InvalidDataException($"Expected a public, concrete actor script with a default constructor: {type}.");
        }

        // The native class and the candidate DLL must agree on both slot order and signatures.
        var shape = new StringBuilder(IsActor ? "orbit-actor-v1/" : "orbit-script-v1/").Append(type.FullName);
        foreach (var field in Properties)
        {
            shape.Append('|').Append(field.NativeType).Append(':').Append(field.Name).Append('=').Append(field.Default);
        }
        foreach (var function in Functions)
        {
            shape.Append('|').Append(function.Name).Append('(').Append(ParameterName(function)).Append(')');
        }
        Schema = BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape.ToString())));
    }

    internal static string ParameterName(MethodInfo method)
    {
        var name = method.GetParameters().SingleOrDefault()?.Name;
        return name == null ? "" : char.ToUpperInvariant(name[0]) + name[1..];
    }

    private static void CheckName(HashSet<string> names, string name)
    {
        if (!IsIdentifier(name) || !names.Add(name))
        {
            throw new InvalidDataException($"Invalid or duplicate UE member name '{name}'.");
        }
    }

    private static bool IsIdentifier(string name)
    {
        return name.Length > 0 && char.IsAsciiLetter(name[0]) && name.All(c => char.IsAsciiLetterOrDigit(c) || c == '_');
    }

    private static ScriptProperty Describe(PropertyInfo p, object? value)
    {
        if (p.PropertyType == typeof(USceneComponent) && value == null)
        {
            return new(p, p.Name, "FOrbitComponentReference", "");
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
        }
        throw new InvalidDataException($"Unsupported type or mismatched default for {p.DeclaringType?.Name}.{p.Name}.");
    }
}
