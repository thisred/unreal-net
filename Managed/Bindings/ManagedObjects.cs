namespace Orbit.Bindings;

// One registry per gameplay DLL version. A failed reload reactivates the previous registry.
internal sealed class ManagedObjectScope(Func<string, Type> resolve, Func<Type, ulong, object, UObject> bind)
{
    private readonly Dictionary<ulong, UObject> _instances = [];
    private readonly Queue<ulong> _keys = [];
    private int _remaining;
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

    // A C# proxy must keep its ordinary fields while UE owns the instance. After native GC,
    // spread validity checks over multiple frames even if the game creates no more objects.
    internal void Sweep(ActorWorld world, bool collected)
    {
        if (collected) _remaining = _keys.Count;
        for (int i = 0; i < 64 && _remaining > 0; i++, _remaining--)
        {
            ulong key = _keys.Dequeue();
            if (_instances[key].IsValid()) _keys.Enqueue(key);
            else
            {
                _instances.Remove(key);
                world.ForgetObject(key);
            }
        }
    }

    internal UObject Get(ulong key, string name)
    {
        if (_instances.TryGetValue(key, out var current)) return current;
        var instance = bind(resolve(name), key, Token);
        _instances.Add(key, instance);
        _keys.Enqueue(key);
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

    internal UObject BindObject(ulong key, string name) => ActiveObjects.Get(key, name);
    internal void ForgetObject(ulong key) => _objects.Remove(key);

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
    internal ScriptAccess? Access { get; private set; }
    internal Delegate?[] Calls { get; private set; } = [];
    private object? _version;
    private bool IsCurrent => _version == null || ReferenceEquals(_owner?.ObjectScope?.Token, _version);

    internal void Attach(ActorWorld world, ulong key, ScriptAccess access, object version, Delegate?[] calls)
    {
        _owner = world;
        _key = key;
        Access = access;
        Calls = calls;
        _version = version;
    }

    protected ActorWorld World => _world;

    private ScriptAccess Native
    {
        get
        {
            var scope = _world.ObjectScope;
            var access = Access ?? throw new InvalidOperationException("Expected a generated UObject instance.");
            access.Enabled = scope!.Writable;
            return access;
        }
    }

    protected int InvokeBlueprint(string name, int argument) => Native.Invoke(name, argument);
    protected ScriptCall OpenBlueprintCall(string name) => Native.RentCall(name);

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
