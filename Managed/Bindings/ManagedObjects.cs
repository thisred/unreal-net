namespace Orbit.Bindings;

// One registry per gameplay DLL version. A failed reload reactivates the previous registry.
internal sealed class ManagedObjectScope(Func<string, Type> resolve, Func<Type, ulong, ScriptAccess> bind)
{
    private readonly Dictionary<ulong, UObject> _instances = [];
    private int _nextSweep = 64;
    internal object Token { get; } = new();
    internal IEnumerable<ulong> Keys => _instances.Keys;
    internal bool Writable { get; set; }

    internal string CheckCreation(Type type)
    {
        if (!Writable) throw new InvalidOperationException("Cannot create a UObject during script recovery.");
        if (type.BaseType != typeof(UObject) || type.IsAbstract || type.IsGenericType ||
            type.FullName is not { Length: > 0 and < 1024 } name || type.Assembly == typeof(UObject).Assembly ||
            resolve(name) != type)
            throw new ArgumentException("Expected a generated UObject class in the active gameplay module.", nameof(type));
        return name;
    }

    internal UObject Get(ActorWorld world, ulong key, string name)
    {
        if (_instances.TryGetValue(key, out var current)) return current;
        if (_instances.Count >= _nextSweep)
        {
            foreach (var entry in _instances)
                if (!entry.Value.IsValid()) _instances.Remove(entry.Key);
            _nextSweep = Math.Max(64, _instances.Count * 2);
        }
        Type type = resolve(name);
        var access = bind(type, key);
        var instance = (UObject)Activator.CreateInstance(type)!;
        instance.Attach(world, key, access, Token);
        _instances.Add(key, instance);
        return instance;
    }
}

public sealed unsafe partial class ActorWorld
{
    internal ManagedObjectScope? ObjectScope
    {
        get;
        set
        {
            // Keep ordinary UE asset identities stable across reload and rollback.
            if (field != null)
                foreach (ulong key in field.Keys) _objects.Remove(key);
            field = value;
        }
    }

    private ManagedObjectScope ActiveObjects => ObjectScope ??
        throw new InvalidOperationException("No gameplay module is active in this world.");

    internal UObject BindObject(ulong key, string name) => ActiveObjects.Get(this, key, name);

    /// <summary>Creates a transient UE instance. Retain it in a live UPROPERTY to survive native GC.</summary>
    public T NewObject<T>() where T : UObject
    {
        var create = (delegate* unmanaged[Cdecl]<uint, char*, int, ulong*, int>)Function(NewManagedObjectSlot);
        string name = ActiveObjects.CheckCreation(typeof(T));
        ulong key;
        fixed (char* text = name)
        {
            int result = create(_mount, text, name.Length, &key);
            if (result == -4) throw new InvalidOperationException($"No generated UE class for {name}. Rebuild the project.");
            AActor.Check(result);
        }
        return GetObjectProxy<T>(key) ?? throw new InvalidOperationException($"UE could not create {name}.");
    }
}

public abstract partial class UObject
{
    private ScriptAccess? _access;
    private object? _version;
    private bool IsCurrent => _version == null || ReferenceEquals(_owner?.ObjectScope?.Token, _version);

    internal void Attach(ActorWorld world, ulong key, ScriptAccess access, object version)
    {
        _owner = world;
        _key = key;
        _access = access;
        _version = version;
    }

    protected ActorWorld World => _world;

    private ScriptAccess Native
    {
        get
        {
            var scope = _world.ObjectScope;
            var access = _access ?? throw new InvalidOperationException("Expected a generated UObject instance.");
            access.Enabled = scope!.Writable;
            return access;
        }
    }

    protected int ReadInt32(string name) => unchecked((int)Native.Read(name));
    protected void WriteInt32(string name, int value) => Native.Write(name, unchecked((uint)value));
    protected float ReadSingle(string name) => BitConverter.UInt32BitsToSingle(Native.Read(name));
    protected void WriteSingle(string name, float value) => Native.Write(name, BitConverter.SingleToUInt32Bits(value));
    protected bool ReadBoolean(string name) => Native.Read(name) != 0;
    protected void WriteBoolean(string name, bool value) => Native.Write(name, value ? 1u : 0u);
    protected string ReadString(string name) => new ScriptValue(Native, name).ReadString();
    protected void WriteString(string name, string value) => new ScriptValue(Native, name).WriteString(value);
    protected int[] ReadIntArray(string name) => new ScriptValue(Native, name).ReadIntArray();
    protected void WriteIntArray(string name, int[] value) => new ScriptValue(Native, name).WriteIntArray(value);
    protected FVector ReadLiveVector(string name) => new ScriptValue(Native, name).ReadLiveVector();
    protected void WriteLiveVector(string name, FVector value) => new ScriptValue(Native, name).WriteLiveVector(value);
    protected AActor? ReadActorReference(string name) => new ScriptValue(Native, name).ReadActorReference();
    protected void WriteActorReference(string name, AActor? value) => new ScriptValue(Native, name).WriteActorReference(value);
    protected UObject? ReadObjectReference(string name) => new ScriptValue(Native, name).ReadObjectReference();
    protected void WriteObjectReference(string name, UObject? value) => new ScriptValue(Native, name).WriteObjectReference(value);
}
