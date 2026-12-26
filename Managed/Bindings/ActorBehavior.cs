namespace Orbit.Bindings;

public abstract partial class ActorBehavior
{
    private CancellationTokenSource? _lifetime;
    internal ActorWorld.TickContext? TickScope;

    /// <summary>For attached behaviors. Canceled on EndPlay or when this version of the script is retired.</summary>
    public CancellationToken LifetimeToken { get; private set; }

    internal AActor NativeActor { get; private set; } = null!;
    internal virtual void Attach(AActor actor)
    {
        NativeActor = actor;
        _lifetime = new CancellationTokenSource();
        LifetimeToken = _lifetime.Token;
    }

    internal void Retire()
    {
        Access = null;
        TickScope = null;
        using var lifetime = _lifetime;
        _lifetime = null;
        lifetime?.Cancel();
    }
    internal Delegate?[] Calls { get; set; } = [];
    internal ScriptAccess? Access
    {
        get;
        set
        {
            if (field != null && field != value)
            {
                field.Enabled = false;
            }
            field = value;
        }
    }

    private protected ScriptAccess Native
    {
        get { return Access ?? throw new ObjectDisposedException(GetType().Name, "No live script binding."); }
    }

    protected int ReadInt32(string name)
    {
        return unchecked((int)Native.Read(name));
    }

    protected void WriteInt32(string name, int value)
    {
        Native.Write(name, unchecked((uint)value));
    }

    protected float ReadSingle(string name)
    {
        return BitConverter.UInt32BitsToSingle(Native.Read(name));
    }

    protected void WriteSingle(string name, float value)
    {
        Native.Write(name, BitConverter.SingleToUInt32Bits(value));
    }

    protected bool ReadBoolean(string name)
    {
        return Native.Read(name) != 0;
    }

    protected void WriteBoolean(string name, bool value)
    {
        Native.Write(name, value ? 1u : 0u);
    }

    protected int InvokeBlueprint(string name, int argument)
    {
        return Native.Invoke(name, argument);
    }

    protected ScriptFrame BeginBlueprintCall(string name)
    {
        return Native.CreateFrame(name);
    }

    protected ScriptCall OpenBlueprintCall(string name)
    {
        return Native.RentCall(name);
    }

    public virtual void BeginPlay()
    {
    }

    public virtual void Tick(float deltaSeconds)
    {
    }

    /// <summary>Validate restored state against the live owner. Native writes are blocked.
    /// Throw to reject the replacement before activation.</summary>
    public virtual void OnReload()
    {
    }

    /// <summary>Apply world changes after this replacement is active. Exceptions are
    /// reported without rolling back an already committed replacement.</summary>
    public virtual void OnReloadCommitted()
    {
    }

    /// <summary>The owner can already be invalid. The reason is UE's EEndPlayReason value.</summary>
    public virtual void EndPlay(int reason)
    {
    }

    /// <summary>Nonnegative values are replies. A negative result signals failure to the native caller.</summary>
    public virtual int OnEvent(string name, int value)
    {
        return -1;
    }

    internal virtual object CaptureState()
    {
        return default(ValueTuple);
    }

    internal virtual void RestoreState(object snapshot)
    {
        if (snapshot is not ValueTuple)
        {
            throw new InvalidOperationException("A stateful actor requires the original shared state type.");
        }
    }
}
