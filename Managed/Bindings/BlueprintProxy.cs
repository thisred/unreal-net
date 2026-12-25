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

/// <summary>A game-thread view of a live UE instance. Operations validate the native class and reflected signature.</summary>
public abstract unsafe class BlueprintProxy
{
    private static readonly Dictionary<string, int> EmptySlots = new(StringComparer.Ordinal);
    private readonly ScriptAccess _access;
    private readonly string _path;
    private readonly ulong _key;
    private readonly int _kind;

    protected BlueprintProxy(AActor target, string path)
        : this(target?.World ?? throw new ArgumentNullException(nameof(target)), target.Id.Key, 1, path, target.Access) { }

    protected BlueprintProxy(UActorComponent target, string path)
        : this(target?.World ?? throw new ArgumentNullException(nameof(target)), target.NativeKey, 2, path, target.Access) { }

    protected BlueprintProxy(UObject target, string path)
        : this(target?.WeakWorld ?? throw new ArgumentNullException(nameof(target)), target.GetNativeKey(target.WeakWorld),
            3, path, target.Access) { }

    private BlueprintProxy(ActorWorld world, ulong key, int kind, string path, ScriptAccess? owner)
    {
        ObjectDisposedException.ThrowIf(owner is { IsCurrent: false } || key == 0, this);
        ArgumentException.ThrowIfNullOrWhiteSpace(path);
        _path = path;
        _kind = kind;
        _key = key;
        _access = new ScriptAccess(world, key, 0, EmptySlots, EmptySlots);
        Dispatch(0, "", [], 0);
    }

    private sealed class ComponentView(UActorComponent target, string path) : BlueprintProxy(target, path);

    internal static MemberCall OpenComponent(UActorComponent target, string path, string name, ReadOnlySpan<byte> kinds) =>
        new ComponentView(target, path).OpenMember(3, name, kinds);

    protected MemberCall OpenMember(int operation, string name, ReadOnlySpan<byte> kinds)
    {
        if (operation is < 1 or > 3 || kinds.Length is < 1 or > 17)
            throw new ArgumentException("Invalid Blueprint member descriptor.");
        return new(this, operation, name, kinds);
    }

    /// <summary>One synchronous call. Its arguments expire when the generated accessor returns.</summary>
    protected internal readonly ref struct MemberCall
    {
        private readonly BlueprintProxy _proxy;
        private readonly int _operation;
        private readonly string _name;
        private readonly ReadOnlySpan<byte> _kinds;
        private readonly ScriptCall _frame;

        internal MemberCall(BlueprintProxy proxy, int operation, string name, ReadOnlySpan<byte> kinds)
        {
            _proxy = proxy;
            _operation = operation;
            _name = name;
            _kinds = kinds;
            _frame = proxy._access.RentMember(name, operation);
        }

        public ScriptValue this[int slot] => _frame[slot];
        public void Invoke() => _frame.InvokeMember(_proxy, _operation, _name, _kinds);
        public void Dispose() => _frame.Dispose();
    }

    internal void Dispatch(int operation, string name, ReadOnlySpan<byte> kinds, nint frame)
    {
        ObjectDisposedException.ThrowIf(!_access.IsCurrent, this);
        if (operation > 1 && !_access.Enabled)
            throw new InvalidOperationException("A candidate script cannot change the live world during recovery.");
        var invoke = (delegate* unmanaged[Cdecl]<ulong, int, char*, int, int, char*, int, byte*, int, nint, int>)
            _access.Function(ActorWorld.BlueprintMemberSlot);
        int result;
        fixed (char* path = _path, member = name)
        fixed (byte* signature = kinds)
            result = invoke(_key, _kind, path, _path.Length, operation, member, name.Length, signature, kinds.Length, frame);
        if (result == 0) return;
        ObjectDisposedException.ThrowIf(result == -1, this);
        if (operation == 0 && result == -4)
            throw new InvalidCastException($"UE target is not an instance of {_path} or a subclass.");
        if (result == -4)
            throw new InvalidOperationException($"Check the exact member name, Blueprint access and signature of {_path}.{name}.");
        throw new InvalidOperationException($"UE rejected Blueprint operation {operation} on {_path}.{name} ({result}).");
    }
}
