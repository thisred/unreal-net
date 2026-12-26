namespace Orbit.Bindings;

/// <summary>Generate a typed view of an existing Blueprint or native class, without generating a new UClass.</summary>
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class BlueprintProxyAttribute(string classPath) : Attribute
{
    public string ClassPath { get; } = classPath;
}

/// <summary>Use the exact UE property or function name, or supply it explicitly when it differs from the C# name.</summary>
[AttributeUsage(AttributeTargets.Property | AttributeTargets.Method, Inherited = false)]
public sealed class BlueprintMemberAttribute(string? name = null) : Attribute
{
    public string? Name { get; } = name;
}

[AttributeUsage(AttributeTargets.Class | AttributeTargets.Enum | AttributeTargets.Struct, Inherited = false)]
[System.ComponentModel.EditorBrowsable(System.ComponentModel.EditorBrowsableState.Never)]
public sealed class NativeReferenceAttribute(string descriptor) : Attribute
{
    public string Descriptor { get; } = descriptor;
    public string? Layout { get; set; }
    public bool ManagedView { get; set; }
}

public interface INativeView<T, in TSource> where T : BlueprintProxy
{
    static abstract T Wrap(TSource source);
}

/// <summary>Create a checked view without losing the underlying UE object or keeping it alive.</summary>
public static class NativeViews
{
    public static T As<T>(this AActor source) where T : BlueprintProxy, INativeView<T, AActor> =>
        T.Wrap(source ?? throw new ArgumentNullException(nameof(source)));

    public static T As<T>(this UObject source) where T : BlueprintProxy, INativeView<T, UObject> =>
        T.Wrap(source ?? throw new ArgumentNullException(nameof(source)));

    public static T As<T>(this UActorComponent source) where T : BlueprintProxy, INativeView<T, UActorComponent> =>
        T.Wrap(source ?? throw new ArgumentNullException(nameof(source)));
}

public readonly unsafe partial struct ScriptValue
{
    public T? ReadNativeActor<T>() where T : BlueprintProxy, INativeView<T, AActor> =>
        ReadActorReference() is { } value ? T.Wrap(value) : null;

    public void WriteNativeActor<T>(T? value) where T : BlueprintProxy, INativeView<T, AActor> =>
        WriteActorReference((AActor?)value?.Target);

    public T? ReadNativeObject<T>() where T : BlueprintProxy, INativeView<T, UObject> =>
        ReadObjectReference() is { } value ? T.Wrap(value) : null;

    public void WriteNativeObject<T>(T? value) where T : BlueprintProxy, INativeView<T, UObject> =>
        WriteObjectReference((UObject?)value?.Target);

    public T? ReadNativeComponent<T>() where T : UActorComponent
    {
        ulong key;
        ReadExact(ScriptValueKind.NativeComponent, &key, 1);
        return key == 0 ? null : _access.World.GetComponentProxy<T>(key);
    }

    public void WriteNativeComponent<T>(T? value) where T : UActorComponent
    {
        ulong key = value?.GetNativeKey(_access.World) ?? 0;
        WriteBuffer(ScriptValueKind.NativeComponent, &key, 1);
    }

    public T? ReadNativeComponentView<T>() where T : BlueprintProxy, INativeView<T, UActorComponent> =>
        ReadNativeComponent<UActorComponent>() is { } value ? T.Wrap(value) : null;

    public void WriteNativeComponentView<T>(T? value) where T : BlueprintProxy, INativeView<T, UActorComponent> =>
        WriteNativeComponent((UActorComponent?)value?.Target);
}

/// <summary>A game-thread view of a live UE instance. Operations validate the native class and reflected signature.</summary>
public abstract unsafe partial class BlueprintProxy
{
    private static readonly Dictionary<string, int> EmptySlots = new(StringComparer.Ordinal);
    private readonly ScriptAccess _access;
    private readonly string _path;
    private readonly ulong _key;
    private readonly int _kind;
    public object Target { get; }

    protected BlueprintProxy(AActor target, string path)
        : this(target?.World ?? throw new ArgumentNullException(nameof(target)), target.Id.Key, 1, path, target.Access, target) { }

    protected BlueprintProxy(UActorComponent target, string path)
        : this(target?.World ?? throw new ArgumentNullException(nameof(target)), target.NativeKey, 2, path, target.Access, target) { }

    protected BlueprintProxy(UObject target, string path)
        : this(target?.WeakWorld ?? throw new ArgumentNullException(nameof(target)), target.GetNativeKey(target.WeakWorld),
            3, path, target.Access, target) { }

    private BlueprintProxy(ActorWorld world, ulong key, int kind, string path, ScriptAccess? owner, object target)
    {
        ObjectDisposedException.ThrowIf(owner is { IsCurrent: false } || key == 0, this);
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        Target = target;
        _path = path;
        _kind = kind;
        _key = key;
        _access = new ScriptAccess(world, key, 0, EmptySlots, EmptySlots);
        // Static calls resolve their library and mounted world together at invocation.
        if (kind != 4) Dispatch(0, "", [], 0);
    }

    private sealed class LibraryView(ActorWorld world, string path)
        : BlueprintProxy(world, world.BindingMount, 4, path, null, world);

    internal static MemberCall OpenLibrary(ActorWorld world, string path, string name, ReadOnlySpan<byte> kinds, string constraints = "")
    {
        ArgumentNullException.ThrowIfNull(world);
        return new LibraryView(world, path).OpenMember(3, name, kinds, constraints);
    }

    private sealed class ParentActor(AActor target) : BlueprintProxy(target, "/Script/Engine.Actor");
    private sealed class ParentObject(UObject target) : BlueprintProxy(target, "/Script/CoreUObject.Object");

    internal static MemberCall OpenSuper(object target, string name, ReadOnlySpan<byte> kinds)
    {
        BlueprintProxy view = target switch
        {
            AActor actor => new ParentActor(actor),
            UObject instance => new ParentObject(instance),
            UActorComponent part => new ComponentView(part, "/Script/Engine.ActorComponent"),
            _ => throw new InvalidOperationException("A native parent call requires the active UE receiver.")
        };
        return new MemberCall(view, 6, name, kinds, "");
    }

    private sealed class ComponentView(UActorComponent target, string path) : BlueprintProxy(target, path);

    internal static MemberCall OpenComponent(UActorComponent target, string path, string name, ReadOnlySpan<byte> kinds, string constraints = "") =>
        new ComponentView(target, path).OpenMember(3, name, kinds, constraints);

    protected MemberCall OpenMember(int operation, string name, ReadOnlySpan<byte> kinds, string constraints = "")
    {
        if (operation is < 1 or > 3 || kinds.Length is < 1 or > 17)
            throw new ArgumentException("Invalid Blueprint member descriptor.");
        return new(this, operation, name, kinds, constraints);
    }

    /// <summary>One synchronous call. Its arguments expire when the generated accessor returns.</summary>
    protected internal readonly ref struct MemberCall
    {
        private readonly BlueprintProxy _proxy;
        private readonly int _operation;
        private readonly string _name;
        private readonly ReadOnlySpan<byte> _kinds;
        private readonly string _constraints;
        private readonly ScriptCall _frame;

        internal MemberCall(BlueprintProxy proxy, int operation, string name, ReadOnlySpan<byte> kinds, string constraints)
        {
            _proxy = proxy;
            _operation = operation;
            _name = name;
            _kinds = kinds;
            _constraints = constraints;
            _frame = proxy._access.RentMember(name, operation);
        }

        public ScriptValue this[int slot] => _frame[slot];
        public void Invoke() => _frame.InvokeMember(_proxy, _operation, _name, _kinds, _constraints);
        public void Dispose() => _frame.Dispose();
    }

    private static int InvokeMember(ActorWorld world, ulong key, int kind, string classPath, int operation,
        string name, ReadOnlySpan<byte> kinds, nint frame, string constraints)
    {
        var invoke = (delegate* unmanaged[Cdecl]<ulong, int, char*, int, int, char*, int, byte*, int, nint, char*, int, int>)
            world.Function(ActorWorld.BlueprintMemberSlot, recoverySafe: operation is 0 or 1);
        fixed (char* path = classPath, member = name, types = constraints)
        fixed (byte* signature = kinds)
            return invoke(key, kind, path, classPath.Length, operation, member, name.Length, signature, kinds.Length,
                frame, types, constraints.Length);
    }

    internal static bool Matches(object target, string classPath)
    {
        // Op 0 performs UE's IsA check without loading assets or invoking any member.
        ObjectDisposedException.ThrowIf(target is ActorBehavior { Access.IsCurrent: false }
            or ActorBehavior { NativeActor: not null, Access: null }, target);
        (ActorWorld world, ulong key, int kind) = target switch
        {
            AActor actor => (actor.World, actor.Id.Key, 1),
            UActorComponent part => (part.World, part.NativeKey, 2),
            UObject obj => (obj.WeakWorld, obj.GetNativeKey(obj.WeakWorld), 3),
            _ => throw new ArgumentException("Expected a UE actor, component or object.", nameof(target))
        };
        return InvokeMember(world, key, kind, classPath, 0, "", [], 0, "") switch
        {
            0 => true,
            -4 => false,
            -1 => throw new ObjectDisposedException(target.GetType().Name),
            var status => throw new InvalidOperationException($"Failed to check UE class {classPath} ({status}).")
        };
    }

    internal void Dispatch(int operation, string name, ReadOnlySpan<byte> kinds, nint frame, string constraints = "")
    {
        ObjectDisposedException.ThrowIf(!_access.IsCurrent, this);
        if (operation > 1 && !_access.Enabled)
            throw new InvalidOperationException("A candidate script cannot change the live world during recovery.");
        int result = InvokeMember(_access.World, _key, _kind, _path, operation, name, kinds, frame, constraints);
        if (result == 0) return;
        ObjectDisposedException.ThrowIf(result == -1, this);
        if (operation == 6 && result == -4)
            throw new InvalidOperationException($"Call the native base of {name} once, inside its active override on the same object.");
        if (operation == 0 && result == -4)
            throw new InvalidCastException($"UE target is not an instance of {_path} or a subclass.");
        if (result == -4)
            throw new InvalidOperationException($"Check the exact member name, Blueprint access and signature of {_path}.{name}.");
        throw new InvalidOperationException($"UE rejected Blueprint operation {operation} on {_path}.{name} ({result}).");
    }
}
