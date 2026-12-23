using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed class PanelSession : IDisposable
{
    private readonly IScanScreen _screen;
    private bool _switchRequested;
    internal uint Id { get; }
    internal OrbitPanel View { get; }

    internal PanelSession(uint id, IGameEntry game, ScanState state, string? probe)
    {
        Id = id;
        View = new OrbitPanel(id);
        if (probe != null)
        {
            ReadbackProbe.VerifyText(View.Status);
        }
        _screen = game.CreateScreen(View, state);
        View.Swap.OnClicked += RequestSwitch;
        try
        {
            _screen.Open();
        }
        catch
        {
            Dispose();
            throw;
        }
    }

    private void RequestSwitch()
    {
        _switchRequested = true;
    }

    internal bool Dispatch(int slot, int signal)
    {
        View.Dispatch(slot, signal);
        bool requested = _switchRequested;
        _switchRequested = false;
        return requested;
    }

    internal void Reject(Exception error)
    {
        _screen.Refresh();
        View.Status.SetText($"Patch rejected   /   {error.GetType().Name}");
    }

    public void Dispose()
    {
        View.Swap.OnClicked -= RequestSwitch;
        _screen.Dispose();
    }
}
