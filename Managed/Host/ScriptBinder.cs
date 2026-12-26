using System.Reflection;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed class ScriptBinder(ActorWorld world)
{
    // Type and MethodInfo references must stay within the lifetime of one version.
    private readonly Dictionary<Type, ScriptSurface> _surfaces = [];

    private ScriptSurface Surface(Type type)
    {
        if (!_surfaces.TryGetValue(type, out var surface))
        {
            surface = new ScriptSurface(type);
            _surfaces.Add(type, surface);
        }
        return surface;
    }

    private ScriptAccess Open(Type type, ScriptSurface surface, ulong owner, uint id)
    {
        var access = new ScriptAccess(world, owner, id, surface.LiveSlots, surface.EventSlots);
        if (access.Read(-1) != surface.Schema)
        {
            throw new InvalidDataException($"Blueprint property or function signature mismatch for {type.Name}.");
        }
        return access;
    }

    internal UObject BindObject(Type type, ulong key, object version)
    {
        var surface = Surface(type);
        if (!surface.IsObject || type.IsAbstract)
            throw new TypeLoadException($"Expected a concrete managed UObject for {type.FullName}.");
        var access = Open(type, surface, key, 0);
        var instance = (UObject)Activator.CreateInstance(type)!;
        instance.Attach(world, key, access, version, BindCalls(instance, surface));
        return instance;
    }

    internal void Bind(ActorBehavior script, uint id)
    {
        Type type = script.GetType();
        var surface = Surface(type);
        ulong owner = script.NativeActor.Id.Key;
        var access = Open(type, surface, owner, id);
        script.Access = access;
        if (surface.IsComponent) ((UActorComponent)script).BindComponent(access.Read(-2));
        for (int i = 0; i < surface.Properties.Count; i++)
        {
            var field = surface.Properties[i];
            if (field.Live)
            {
                continue;
            }
            ulong raw = access.Read(i);
            object value = field.NativeType switch
            {
                "bool" => raw != 0,
                "int32" => unchecked((int)raw),
                "float" => BitConverter.UInt32BitsToSingle((uint)raw),
                "double" => BitConverter.UInt64BitsToDouble(raw),
                "FOrbitComponentReference" when raw != 0 => world.GetComponentProxy<USceneComponent>(raw),
                _ => throw new InvalidOperationException($"Invalid Blueprint setting {type.Name}.{field.Name}.")
            };
            field.Property.SetValue(script, value);
        }
        // Default subobjects are constructed once by UE. Bind the existing objects again before OnReload.
        for (int i = 0; i < surface.Components.Count; i++)
        {
            var component = surface.Components[i];
            ulong key = access.Read(surface.Properties.Count + i);
            var proxy = key == 0 ? null : component.IsManaged
                ? world.FindComponentScript(owner, key)
                : world.GetComponentProxy(key);
            if (!component.Property.PropertyType.IsInstanceOfType(proxy))
            {
                throw new InvalidDataException($"Expected native {component.NativeType} for {type.Name}.{component.Name}.");
            }
            component.Property.SetValue(script, proxy);
        }

        foreach (var (property, baseType) in surface.ActorClasses)
            property.SetValue(script, world.ReadActorClassProperty(owner, property.Name, baseType));

        script.Calls = BindCalls(script, surface);
    }

    // A slot is either a scalar call, a framed call, or an outgoing-only Blueprint event.
    // Keep the bound delegates on the game instance, out of shared caches and borrowed values.
    private static Delegate?[] BindCalls(object script, ScriptSurface surface)
    {
        if (surface.Functions.Count == 0) return [];
        var calls = new Delegate?[surface.Functions.Count];
        for (int i = 0; i < calls.Length; i++)
        {
            var method = surface.Functions[i];
            var kind = ScriptSurface.KindOf(method);
            if (kind is FunctionKind.BlueprintImplementableEvent or FunctionKind.Delegate) continue;
            if (ScriptSurface.UsesFrame(method))
            {
                // The private thunk stays on the declaring class. Its call on the concrete
                // instance dispatches to any C# override, just like the scalar delegate.
                var type = method.DeclaringType!;
                const BindingFlags flags = BindingFlags.NonPublic | BindingFlags.Instance |
                    BindingFlags.DeclaredOnly | BindingFlags.ExactBinding;
                string name = "__OrbitCall_" + method.Name;
                var thunk = type.GetMethod(name, flags, [typeof(ScriptCall)]) ??
                    type.GetMethod(name, flags, [typeof(ScriptFrame)]);
                if (thunk == null || !thunk.IsDefined(typeof(GeneratedBindingAttribute)))
                {
                    throw new InvalidDataException($"Missing generated binding for {type.Name}.{method.Name}.");
                }
                calls[i] = thunk.GetParameters()[0].ParameterType == typeof(ScriptCall)
                    ? thunk.CreateDelegate<Action<ScriptCall>>(script)
                    : thunk.CreateDelegate<Action<ScriptFrame>>(script);
                continue;
            }
            // RPC entry points send via UE. Incoming calls must run the implementation directly.
            calls[i] = BindMethod(script, ScriptSurface.IsNativeEvent(kind)
                ? ScriptSurface.NativeImplementation(method) : method);
        }
        return calls;
    }

    private static Func<int, int> BindMethod(object script, MethodInfo method)
    {
        bool argument = method.GetParameters().Length != 0;
        if (method.ReturnType == typeof(void))
        {
            if (argument)
            {
                var call = method.CreateDelegate<Action<int>>(script);
                return value => { call(value); return 0; };
            }
            var invoke = method.CreateDelegate<Action>(script);
            return _ => { invoke(); return 0; };
        }
        if (argument)
        {
            return method.CreateDelegate<Func<int, int>>(script);
        }
        var query = method.CreateDelegate<Func<int>>(script);
        return _ => query();
    }
}
