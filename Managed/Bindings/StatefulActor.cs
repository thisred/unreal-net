namespace Orbit.Bindings;

/// <summary>Only the shared value state survives a replacement of the managed actor instance.</summary>
public abstract class AActor<TState> : AActor where TState : unmanaged
{
    protected TState State;

    protected AActor()
    {
        if (typeof(TState).IsCollectible)
        {
            throw new InvalidOperationException("Actor state must be declared outside the hot-reload module.");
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
            throw new InvalidOperationException("The new actor requires a different state type.");
        }
        State = state;
    }
}
