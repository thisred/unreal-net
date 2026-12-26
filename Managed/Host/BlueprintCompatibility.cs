using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using Orbit.Bindings;

namespace Orbit.Host;

// Shared source for the exporter and the runtime. Keep no Type references once the
// check returns. The entry and candidate assemblies belong to collectible contexts.
internal static class BlueprintCompatibility
{
    private const BindingFlags Members = BindingFlags.Public | BindingFlags.Instance | BindingFlags.DeclaredOnly;

    internal static string Stamp(IEnumerable<Type> types)
    {
        var records = new List<string>();
        foreach (var type in types)
        {
            if (type.IsValueType && type.GetCustomAttribute<NativeReferenceAttribute>() is { Layout: not null } value)
                records.Add(Join("value", value.Descriptor, value.Layout));
            if (!type.IsSubclassOf(typeof(BlueprintProxy)) ||
                type.GetCustomAttribute<BlueprintProxyAttribute>() is not { } view) continue;
            var reference = type.GetCustomAttribute<NativeReferenceAttribute>();
            string path = Join(view.ClassPath, reference?.Descriptor ?? "", reference?.ManagedView == true ? "managed" : "");
            records.Add(Join("view", path));
            foreach (var member in type.GetMembers(Members))
            {
                if (member.GetCustomAttribute<BlueprintMemberAttribute>() is not { } marker) continue;
                string name = marker.Name ?? member.Name;
                if (member is PropertyInfo property)
                {
                    records.Add(Join("property", path, name, Describe(property.PropertyType),
                        property.GetMethod == null ? "" : "get", property.SetMethod == null ? "" : "set"));
                }
                else if (member is MethodInfo method)
                {
                    // Preserve order and names: swapping two pins of the same type must be detectable.
                    var pins = method.GetParameters().Select(p => Join(
                        p.IsOut ? "out" : p.ParameterType.IsByRef ? "ref" : "in",
                        p.Name ?? "", Describe(p.ParameterType)));
                    records.Add(Join("method", path, name, Describe(method.ReturnType), string.Concat(pins)));
                }
            }
        }
        if (records.Count == 0) return "";
        records.Sort(StringComparer.Ordinal);
        string text = string.Concat(records);
        return Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(text)));
    }

    private static string Describe(Type type)
    {
        if (type.IsByRef) return Describe(type.GetElementType()!);
        if (type.IsArray) return Join("array", Describe(type.GetElementType()!));
        if (type.IsConstructedGenericType)
            return Join(type.GetGenericTypeDefinition().FullName!, string.Concat(type.GenericTypeArguments.Select(Describe)));
        if (type.GetCustomAttribute<NativeReferenceAttribute>() is { } native)
            return Join("native", native.Descriptor, native.Layout ?? "", native.ManagedView ? "managed" : "");
        if (type.GetCustomAttribute<BlueprintProxyAttribute>() is { } proxy)
            return Join("view", proxy.ClassPath);
        return Join("type", type.FullName ?? type.Name);
    }

    private static string Join(params string[] parts)
    {
        var text = new StringBuilder();
        foreach (string part in parts) text.Append(part.Length).Append(':').Append(part);
        return text.ToString();
    }
}
