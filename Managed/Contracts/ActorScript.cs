using Orbit.Bindings;

namespace Orbit.Contracts;

public abstract class ActorScript
{
    public AActor Owner { get; internal set; } = null!;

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

    internal abstract object CaptureState();
    internal abstract void RestoreState(object snapshot);
}

/// <summary>Use a value type in the shared contracts assembly to preserve data across DLL replacements.</summary>
public abstract class ActorScript<TState> : ActorScript where TState : unmanaged
{
    protected TState State;

    protected ActorScript()
    {
        if (typeof(TState).IsCollectible)
        {
            throw new InvalidOperationException("Script state must be declared outside the hot-reload module.");
        }
    }

    internal sealed override object CaptureState()
    {
        return State;
    }

    internal sealed override void RestoreState(object snapshot)
    {
        if (snapshot is not TState state)
        {
            throw new InvalidOperationException("The new script requires a different state type.");
        }
        State = state;
    }
}
