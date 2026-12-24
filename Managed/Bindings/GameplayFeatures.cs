namespace Orbit.Bindings;

public sealed partial class ActorWorld
{
    // Bound by the standalone host to this world only. The catalog never retains the world.
    internal Action<string?>? TravelToFeature { get; set; }

    /// <summary>Validate a locally installed gameplay package and request travel on the game thread.</summary>
    public void EnterFeature(string id)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(id);
        Travel(id);
    }

    /// <summary>Request travel to the packaged project's default map.</summary>
    public void ReturnToLobby() => Travel(null);

    private void Travel(string? id)
    {
        if (Environment.CurrentManagedThreadId != _thread || TravelToFeature == null)
            throw new InvalidOperationException("Gameplay travel requires an active feature-enabled world on the game thread.");
        TravelToFeature(id);
    }
}
