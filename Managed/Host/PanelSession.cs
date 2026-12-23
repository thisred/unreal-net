using System.Runtime.CompilerServices;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed class PanelSession(uint mount, string? evidence) : IDisposable
{
    private ScanState _state = new();
    private OrbitPanel? _view;
    private GameModule? _module;
    private bool _switchRequested;
    private readonly List<WeakReference> _retired = [];
    private WeakReference? _rejected;
    private int _verified;
    internal ActorScripts? Scripts { get; private set; }

    internal void Start()
    {
        SwitchTo(1);
        if (evidence != null)
        {
            ReadbackProbe.WriteRuntime(evidence);
            ReadbackProbe.VerifyPanel(_view!);
            if (_view!.World is { } world)
            {
                ActorProbe.VerifyBindings(evidence, world, _state.Target!);
                ComponentProbe.VerifyBindings(evidence, world, _state.Target!, _state.SignalMesh!);
            }
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    internal void Dispatch(int slot, int signal)
    {
        var previousTarget = _state.Target;
        var previousMesh = _state.SignalMesh;
        bool alreadyExpired = evidence != null && previousTarget != null && !previousTarget.IsValid();
        var previousModule = _module;
        _view!.Dispatch(slot, signal);
        if (_switchRequested)
        {
            _switchRequested = false;
            SwitchTo(_module!.Screen.Version == 1 ? 2 : 1);
        }
        if (evidence != null)
        {
            ReadbackProbe.VerifyPanel(_view!);
            if (_view!.World is { } world)
            {
                ActorProbe.VerifyTransition(evidence, world, previousTarget!, _state.Target!,
                    !ReferenceEquals(previousModule, _module), alreadyExpired);
                ComponentProbe.VerifyTransition(evidence, previousMesh!, _state.Target!, _state.SignalMesh!,
                    !ReferenceEquals(previousModule, _module), alreadyExpired);
            }
        }
    }

    // Event dispatch must have returned, including any JIT temporaries holding the previous screen.
    internal void VerifyUnloads()
    {
        if (evidence != null && _rejected != null)
        {
            ReadbackProbe.VerifyRejection(evidence, _rejected);
            _rejected = null;
        }
        if (evidence != null && _retired.Count > _verified)
        {
            ReadbackProbe.VerifyUnloads(evidence, _retired);
            _verified = _retired.Count;
        }
    }

    private void RequestSwitch()
    {
        _switchRequested = true;
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private void SwitchTo(int version)
    {
        var previous = _module;
        var oldScripts = Scripts;
        var nextView = new OrbitPanel(mount);
        var nextState = new ScanState
        {
            Percent = _state.Percent,
            Samples = _state.Samples,
            Target = _state.Target,
            SignalMesh = _state.SignalMesh
        };
        GameModule? candidate = null;
        try
        {
            if (previous == null && evidence != null)
            {
                ReadbackProbe.VerifyText(nextView.Status);
            }
            candidate = GameModule.Create(version, nextView, nextState);
            if (nextView.World is { } world)
            {
                var scripts = new ActorScripts(candidate, world, evidence);
                scripts.Restore(oldScripts);
                // Opening a screen can synchronously spawn actors that call back into this session.
                Scripts = scripts;
            }
            nextView.Swap.OnClicked += RequestSwitch;
            candidate.Screen.Open();
        }
        catch (Exception ex)
        {
            Scripts = oldScripts;
            nextView.Swap.OnClicked -= RequestSwitch;
            if (evidence != null && candidate != null)
            {
                _rejected = new WeakReference(candidate, trackResurrection: true);
            }
            candidate?.Retire();
            if (previous == null)
            {
                throw;
            }
            previous.Screen.Refresh();
            _view!.Status.SetText($"Patch rejected   /   {ex.GetType().Name}");
            return;
        }

        var oldView = _view;
        _module = candidate;
        _view = nextView;
        _state = nextState;
        if (previous != null)
        {
            Scripts?.RecordReloads();
            oldView!.Swap.OnClicked -= RequestSwitch;
            if (evidence != null)
            {
                _retired.Add(new WeakReference(previous, trackResurrection: true));
            }
            previous.Retire();
        }
    }

    public void Dispose()
    {
        if (_view != null)
        {
            _view.Swap.OnClicked -= RequestSwitch;
        }
        _view = null;
        Scripts?.EndRemaining();
        Scripts = null;
        _module?.Retire();
        _module = null;
    }
}
