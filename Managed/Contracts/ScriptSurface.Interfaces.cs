using System.Buffers.Binary;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;

namespace Orbit.Contracts;

internal sealed partial class ScriptSurface
{
    internal bool IsInterface { get; }
    internal Type? InterfaceParent { get; private set; }
    internal List<Type> DeclaredInterfaces { get; } = [];
    internal HashSet<Type> InterfaceReferences { get; } = [];
    internal Dictionary<string, MethodInfo> InterfaceMethods { get; } = new(StringComparer.OrdinalIgnoreCase);

    private const BindingFlags InterfaceFlags = BindingFlags.DeclaredOnly | BindingFlags.Public |
        BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Static;

    // GetInterfaces includes the entire transitive graph. Only list direct bases in C++.
    private static Type[] DirectInterfaces(Type[] interfaces) =>
        interfaces.Where(parent => !interfaces.Any(child => child != parent && parent.IsAssignableFrom(child)))
            .OrderBy(t => t.FullName, StringComparer.Ordinal).ToArray();

    private void AppendInterface(StringBuilder shape, string role, Type contract)
    {
        InterfaceReferences.Add(contract);
        var definition = new ScriptSurface(contract);
        shape.Append('|').Append(role).Append(':').Append(contract.FullName).Append(':').Append(definition.Schema.ToString("X16"));
    }

    private ulong DescribeInterface(Type type, HashSet<string> names)
    {
        if (!type.IsInterface || !type.IsPublic || type.IsGenericType || type.Name.Length < 2 || type.Name[0] != 'I' ||
            type.FullName is not { Length: < 1024 } route || !route.Split('.').All(IsIdentifier) || !IsIdentifier(type.Name[1..]))
            throw new InvalidDataException($"Expected a public, non-generic I-prefixed [UInterface]: {type}.");
        var bases = type.GetInterfaces();
        var direct = DirectInterfaces(bases);
        if (direct.Length > 1 || bases.Any(i => !i.IsDefined(typeof(UInterfaceAttribute), false)))
            throw new InvalidDataException($"An interface can extend only one [UInterface]: {type}.");
        var shape = new StringBuilder("orbit-interface-v1/").Append(route);
        InterfaceParent = direct.SingleOrDefault();
        if (InterfaceParent != null) AppendInterface(shape, "base", InterfaceParent);
        names.UnionWith([type.Name, "StaticClass", "GENERATED_BODY", "GetClass", "_getUObject"]);
        void Reserve(string name)
        {
            CheckName(names, name);
            CheckName(names, name + "_Implementation");
            CheckName(names, "Execute_" + name);
        }
        foreach (var inherited in bases.SelectMany(t => t.GetMethods(InterfaceFlags))) Reserve(inherited.Name);
        var nullability = new NullabilityInfoContext();
        foreach (var member in type.GetMembers(InterfaceFlags).OrderBy(m => m.Name, StringComparer.Ordinal))
        {
            if (member is not MethodInfo { IsPublic: true, IsAbstract: true, IsStatic: false } method ||
                !method.IsDefined(typeof(UFunctionAttribute), false) || KindOf(method) != FunctionKind.Callable ||
                method.Name.Length + "_Implementation".Length >= 1024)
                throw new InvalidDataException($"Declare only public abstract [UFunction] methods on {type.Name}: {member.Name}.");
            Reserve(method.Name);
            AppendFunction(shape, method, nullability);
            Functions.Add(method);
        }
        if (Functions.Count == 0)
            throw new InvalidDataException($"[UInterface] requires at least one declared [UFunction]: {type}.");
        return BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape.ToString())));
    }

    private void ResolveInterfaces(Type type, ScriptSurface? parent, HashSet<string> names)
    {
        var contracts = type.GetInterfaces().Where(t => t.IsDefined(typeof(UInterfaceAttribute), false)).ToArray();
        if (contracts.Length == 0) return;
        if (!IsUClass) throw new InvalidDataException($"A [UInterface] implementation requires [UClass] on {type}.");
        var direct = DirectInterfaces(contracts.Where(t => !t.IsAssignableFrom(type.BaseType)).ToArray());
        foreach (var contract in direct)
        {
            if (contract.GetInterfaces().Any(baseType => baseType.IsAssignableFrom(type.BaseType) ||
                direct.Any(other => other != contract && baseType.IsAssignableFrom(other))))
                throw new InvalidDataException($"Ambiguous native interface inheritance on {type}: {contract.Name}.");
            DeclaredInterfaces.Add(contract);
        }

        var declared = type.GetMembers(InterfaceFlags);
        foreach (var contract in contracts.OrderBy(t => t.FullName, StringComparer.Ordinal))
        {
            bool inherited = contract.IsAssignableFrom(type.BaseType);
            var map = type.GetInterfaceMap(contract);
            foreach (var (method, implementation) in map.InterfaceMethods.Zip(map.TargetMethods))
            {
                string member = $"{type.Name}.{method.Name}";
                if (!InterfaceMethods.TryAdd(method.Name, method))
                    throw new InvalidDataException($"Duplicate native interface method {member}.");
                var reflected = Functions.FirstOrDefault(m => m.Name == method.Name);
                if (implementation == null || !implementation.IsPublic || reflected == null ||
                    KindOf(reflected) != FunctionKind.Callable ||
                    !implementation.GetBaseDefinition().HasSameMetadataDefinitionAs(reflected.GetBaseDefinition()) ||
                    (inherited ? parent?.InterfaceMethods.ContainsKey(method.Name) != true : reflected.DeclaringType != type))
                    throw new InvalidDataException($"Expected a public [UFunction] implementation of {contract.Name} on {member}.");
                if (declared.Any(m => m.Name.Equals(method.Name, StringComparison.OrdinalIgnoreCase) &&
                        !m.HasSameMetadataDefinitionAs(implementation) ||
                    m.Name.Equals(method.Name + "_Implementation", StringComparison.OrdinalIgnoreCase)))
                    throw new InvalidDataException($"Overloaded or conflicting native interface method {member}.");
                CheckName(names, method.Name + "_Implementation");
                if (Properties.Any(p => p.ReplicatedUsing == method.Name))
                    throw new InvalidDataException($"An interface method cannot be a replication callback: {member}.");
            }
        }
    }
}
