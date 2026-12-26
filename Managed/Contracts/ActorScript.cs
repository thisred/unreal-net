using Orbit.Bindings;

namespace Orbit.Contracts;

public abstract class ActorScript : ActorBehavior
{
    public AActor Owner
    {
        get
        {
            ObjectDisposedException.ThrowIf(Access is not { IsCurrent: true }, this);
            return NativeActor;
        }
    }

    internal abstract override object CaptureState();
    internal abstract override void RestoreState(object snapshot);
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
