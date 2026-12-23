namespace Orbit.Bindings;

public abstract class ActorBehavior
{
    internal AActor NativeActor { get; private set; } = null!;
    internal virtual void Attach(AActor actor)
    {
        NativeActor = actor;
    }
    internal Func<int, int>[] Calls { get; set; } = [];

    public virtual void BeginPlay()
    {
    }

    public virtual void Tick(float deltaSeconds)
    {
    }

    /// <summary>Called on the replacement script with the live owner and a copy of its prior state.</summary>
    public virtual void OnReload()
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
