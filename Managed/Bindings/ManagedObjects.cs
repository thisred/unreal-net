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
    internal Action<USubsystem>? ActivateSubsystem { get; set; }

    internal Type ResolveComponent(string name)
    {
        var type = resolve(name);
        if (!type.IsSubclassOf(typeof(UActorComponent)) || type.IsGenericType ||
            type.Assembly == typeof(UActorComponent).Assembly)
            throw new TypeLoadException($"Expected a component in the active gameplay module: {name}.");
        return type;
    }

    internal string CheckCreation(Type type)
    {
        if (type.IsAssignableTo(typeof(USubsystem)))
            throw new InvalidOperationException("UE creates subsystems. Use World.GetSubsystem<T>() to access one.");
        if (type.IsAssignableTo(typeof(UUserWidget)))
            throw new InvalidOperationException("Use World.CreateWidget<T>() to create a Widget Blueprint.");
        if (type.IsSubclassOf(typeof(UAnimInstance)))
            throw new InvalidOperationException("Use UAnimInstance.Bind<T>(mesh) to create a mesh-owned animation instance.");
        if (!Writable) throw new InvalidOperationException("Cannot create a UObject during script recovery.");
        return CheckObjectType(type);
    }

    internal string CheckObjectType(Type type)
    {
        if (!type.IsSubclassOf(typeof(UObject)) || type.IsAbstract || type.IsGenericType ||
            type.FullName is not { Length: > 0 and < 1024 } name || type.Assembly == typeof(UObject).Assembly ||
            resolve(name) != type)
            throw new ArgumentException("Expected a concrete generated UObject class in the active gameplay module.", nameof(type));
        return name;
    }

    // A C# proxy must keep its ordinary fields while UE owns the instance. After native GC,
    // spread validity checks over multiple frames even if the game creates no more objects.
    internal unsafe void Sweep(ActorWorld world, bool collected)
    {
        if (collected) _remaining = _keys.Count;
        if (_remaining == 0) return;
        // Visit at most one page per frame. New bindings join the tail for the next GC.
        int count = Math.Min(_remaining, 512);
        var check = (delegate* unmanaged[Cdecl]<uint, ulong*, byte*, int, int>)world.Function(ActorWorld.SweepManagedObjectsSlot);
        ulong* keys = stackalloc ulong[count];
        byte* alive = stackalloc byte[count];
        for (int i = 0; i < count; i++) keys[i] = _keys.Dequeue();
        int status = check(world.BindingMount, keys, alive, count);
        if (status != 0)
        {
            for (int i = 0; i < count; i++) _keys.Enqueue(keys[i]);
            _remaining = _keys.Count;
            AActor.Check(status);
            return;
        }
        _remaining -= count;
        for (int i = 0; i < count; i++)
        {
            ulong key = keys[i];
            if (alive[i] != 0) _keys.Enqueue(key);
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

public unsafe partial class AActor
{
    /// <summary>Register on the authority. Assign the result to a replicated property so clients can find it.</summary>
    public T CreateReplicatedSubobject<T>() where T : UObject
    {
        if (_world.IsReloading || _world.ObjectScope is not { Writable: true } scope ||
            (NativeActor != null && Access is not { Enabled: true }))
            throw new InvalidOperationException("Network registration requires an active gameplay version.");
        string name = scope.CheckCreation(typeof(T));
        var update = (delegate* unmanaged[Cdecl]<ulong, char*, int, ulong*, int>)_world.Function(ActorWorld.NetworkSubobjectSlot);
        ulong key = 0;
        fixed (char* text = name)
            CheckRegistration(update(Id.Key, text, name.Length, &key));
        try
        {
            return _world.GetObjectProxy<T>(key) ?? throw new InvalidOperationException($"UE could not create {name}.");
        }
        catch
        {
            update(Id.Key, null, 0, &key);
            throw;
        }
    }

    /// <summary>Stop sending updates. Clear any replicated references separately.</summary>
    public void RemoveReplicatedSubobject(UObject record)
    {
        ArgumentNullException.ThrowIfNull(record);
        if (_world.IsReloading || _world.ObjectScope is not { Writable: true } ||
            (NativeActor != null && Access is not { Enabled: true }))
            throw new InvalidOperationException("Network registration requires an active gameplay version.");
        var update = (delegate* unmanaged[Cdecl]<ulong, char*, int, ulong*, int>)_world.Function(ActorWorld.NetworkSubobjectSlot);
        ulong key = record.GetNativeKey(_world);
        CheckRegistration(update(Id.Key, null, 0, &key));
    }

    private static void CheckRegistration(int status)
    {
        if (status == -3) throw new InvalidOperationException("Use an authoritative managed Actor with a registered subobject list.");
        if (status == -4) throw new InvalidOperationException("Expected a replicated managed UObject owned by this Actor.");
        Check(status);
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

    internal ManagedObjectScope ActiveObjects => ObjectScope ??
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
    private bool IsCurrent => Access?.IsCurrent ?? true;

    internal void Attach(ActorWorld world, ulong key, ScriptAccess access, object version, Delegate?[] calls)
    {
        _owner = world;
        _key = key;
        access.BindingVersion = version;
        Access = access;
        Calls = calls;
    }

    protected ActorWorld World => _world;

    private ScriptAccess Native
    {
        get
        {
            ObjectDisposedException.ThrowIf(!IsCurrent, this);
            return Access ?? throw new InvalidOperationException("Expected a generated UObject instance.");
        }
    }

    protected int InvokeBlueprint(string name, int argument) => Native.Invoke(name, argument);
    protected ScriptCall OpenBlueprintCall(string name) => Native.RentCall(name);

    protected int ReadInt32(string name) => unchecked((int)Native.Read(name));
    protected void WriteInt32(string name, int value) => Native.Write(name, unchecked((uint)value));
    protected float ReadSingle(string name) => BitConverter.UInt32BitsToSingle(Native.Read(name));
    protected void WriteSingle(string name, float value) => Native.Write(name, BitConverter.SingleToUInt32Bits(value));
    protected double ReadDouble(string name) => new ScriptValue(Native, name).ReadDouble();
    protected void WriteDouble(string name, double value) => new ScriptValue(Native, name).WriteDouble(value);
    protected bool ReadBoolean(string name) => Native.Read(name) != 0;
    protected void WriteBoolean(string name, bool value) => Native.Write(name, value ? 1u : 0u);
    protected string ReadString(string name) => new ScriptValue(Native, name).ReadString();
    protected void WriteString(string name, string value) => new ScriptValue(Native, name).WriteString(value);
    protected int[] ReadIntArray(string name) => new ScriptValue(Native, name).ReadIntArray();
    protected void WriteIntArray(string name, int[] value) => new ScriptValue(Native, name).WriteIntArray(value);
    protected Dictionary<int, int> ReadIntMap(string name) => new ScriptValue(Native, name).ReadIntMap();
    protected void WriteIntMap(string name, Dictionary<int, int> value) => new ScriptValue(Native, name).WriteIntMap(value);
    protected HashSet<int> ReadIntSet(string name) => new ScriptValue(Native, name).ReadIntSet();
    protected void WriteIntSet(string name, HashSet<int> value) => new ScriptValue(Native, name).WriteIntSet(value);
    protected byte ReadEnumByte(string name) => new ScriptValue(Native, name).ReadEnumByte();
    protected void WriteEnumByte(string name, byte value) => new ScriptValue(Native, name).WriteEnumByte(value);
    protected FVector ReadLiveVector(string name) => new ScriptValue(Native, name).ReadLiveVector();
    protected void WriteLiveVector(string name, FVector value) => new ScriptValue(Native, name).WriteLiveVector(value);
    protected AActor? ReadActorReference(string name) => new ScriptValue(Native, name).ReadActorReference();
    protected void WriteActorReference(string name, AActor? value) => new ScriptValue(Native, name).WriteActorReference(value);
    protected T? ReadActorReference<T>(string name) where T : AActor => new ScriptValue(Native, name).ReadActorReference<T>();
    protected void WriteActorReference<T>(string name, T? value) where T : AActor => new ScriptValue(Native, name).WriteActorReference<T>(value);
    protected T? ReadComponentReference<T>(string name) where T : UActorComponent => new ScriptValue(Native, name).ReadComponentReference<T>();
    protected void WriteComponentReference<T>(string name, T? value) where T : UActorComponent => new ScriptValue(Native, name).WriteComponentReference<T>(value);
    protected UObject? ReadObjectReference(string name) => new ScriptValue(Native, name).ReadObjectReference();
    protected void WriteObjectReference(string name, UObject? value) => new ScriptValue(Native, name).WriteObjectReference(value);

    protected T ReadStruct<T, TCodec>(string name) where T : struct where TCodec : IScriptStructCodec<T>
        => new ScriptValue(Native, name).ReadStruct<T, TCodec>();

    protected void WriteStruct<T, TCodec>(string name, T value) where T : struct where TCodec : IScriptStructCodec<T>
        => new ScriptValue(Native, name).WriteStruct<T, TCodec>(value);

    protected T[] ReadStructArray<T, TCodec>(string name) where T : struct where TCodec : IScriptStructCodec<T>
        => new ScriptValue(Native, name).ReadStructArray<T, TCodec>();

    protected void WriteStructArray<T, TCodec>(string name, T[] value) where T : struct where TCodec : IScriptStructCodec<T>
        => new ScriptValue(Native, name).WriteStructArray<T, TCodec>(value);

    protected T ReadContainer<T, TCodec>(string name) where T : class where TCodec : IScriptElement<T>
        => new ScriptValue(Native, name).ReadContainer<T, TCodec>();

    protected void WriteContainer<T, TCodec>(string name, T value) where T : class where TCodec : IScriptElement<T>
        => new ScriptValue(Native, name).WriteContainer<T, TCodec>(value);

    protected LivePath OpenPath(string name) => new(Native, name, default);

    protected LiveMap<TKey, TValue, TKeyCodec, TValueCodec> OpenMap<TKey, TValue, TKeyCodec, TValueCodec>(string name)
        where TKey : notnull where TKeyCodec : IScriptElement<TKey> where TValueCodec : IScriptElement<TValue>
        => new(OpenPath(name));

    protected LiveSet<T, TCodec> OpenSet<T, TCodec>(string name) where TCodec : IScriptElement<T>
        => new(OpenPath(name));

    protected LiveArray<T, TCodec> OpenArray<T, TCodec>(string name) where TCodec : IScriptElement<T>
        => new(OpenPath(name));
}
