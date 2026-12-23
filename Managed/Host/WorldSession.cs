using System.Runtime.CompilerServices;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed class WorldSession(string? probe, string? evidence) : IDisposable
{
    private readonly ActorWorld? _world = WidgetHandle.World;
    private readonly TypedBindingProbe? _typedProbe = probe == null ? null : new();
    private AsyncAssetProbe? _assetProbe;
    private bool _verifyAppearance;
    private readonly List<WeakReference> _retired = [];
    private WeakReference? _rejected;
    private int _verified;
    private ScanState _state = new();
    private PanelSession? _panel;
    private GameModule _module = GameModule.Create(1);
    internal ActorScripts? Scripts { get; private set; }

    internal void Start()
    {
        if (_world != null)
        {
            Scripts = new ActorScripts(_module, _world, evidence);
            _module.Game.StartWorld(_world);
            if (probe != null)
            {
                _assetProbe = new AsyncAssetProbe(probe, _world);
                _assetProbe.Start();
            }
        }
        if (evidence != null)
        {
            ReadbackProbe.WriteRuntime(evidence);
        }
    }

    internal void AttachPanel(uint id)
    {
        if (id == 0 || _panel != null)
        {
            throw new InvalidOperationException("Expected a fresh panel id and an idle UI.");
        }
        WidgetHandle.SelectPanel(id);
        try
        {
            _panel = new PanelSession(id, _module.Game, _state, probe);
            if (probe != null)
            {
                ReadbackProbe.VerifyPanel(_panel.View);
                if (_world != null)
                {
                    ActorProbe.VerifyBindings(probe, _world, _state.Target!);
                    ComponentProbe.VerifyBindings(probe, _world, _state.Target!, _state.SignalMesh!);
                    TypedBindingProbe.VerifyBindings(probe, _world, _state);
                }
            }
        }
        catch
        {
            _panel?.Dispose();
            _panel = null;
            WidgetHandle.SelectPanel(0);
            throw;
        }
    }

    internal void DetachPanel(uint id)
    {
        if (_panel?.Id != id)
        {
            throw new InvalidOperationException("Panel expired.");
        }
        try
        {
            _assetProbe?.BeforeStop();
            _panel.Dispose();
        }
        finally
        {
            _panel = null;
            WidgetHandle.SelectPanel(0);
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    internal void Dispatch(int slot, int signal)
    {
        var panel = _panel ?? throw new InvalidOperationException("No active panel.");
        var previousTarget = _state.Target;
        var previousMesh = _state.SignalMesh;
        var previousOriginal = _state.OriginalMaterial;
        bool expired = probe != null && previousTarget != null && !previousTarget.IsValid();
        var previousModule = _module;
        if (panel.Dispatch(slot, signal))
        {
            try
            {
                Reload(_module.Game.Version == 1 ? 2 : 1);
            }
            catch (Exception ex) when (ReferenceEquals(previousModule, _module))
            {
                panel.Reject(ex);
            }
        }
        if (probe != null)
        {
            ReadbackProbe.VerifyPanel(_panel!.View);
            if (_world != null)
            {
                bool changed = !ReferenceEquals(previousModule, _module);
                ActorProbe.VerifyTransition(probe, _world, previousTarget!, _state.Target!, changed, expired);
                ComponentProbe.VerifyTransition(probe, previousMesh!, _state.Target!, _state.SignalMesh!, changed, expired);
                if (changed)
                {
                    _verifyAppearance = true;
                    _typedProbe!.VerifySwap(probe, _state, previousOriginal, _module.Game.Version);
                }
            }
        }
    }

    internal void PumpAssetLoads()
    {
        if (_world == null)
        {
            return;
        }
        _world.PumpAssetLoads();
        if (_verifyAppearance && !_world.HasPendingAssets)
        {
            AssetProbe.VerifySwap(_world, _state.SignalMesh!, _module.Game.Version);
            _verifyAppearance = false;
        }
    }

    internal void Stopped(int remaining)
    {
        _assetProbe?.Stopped(remaining);
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    internal void Reload(int version)
    {
        var oldScripts = Scripts;
        if (oldScripts is { IsDispatching: true })
        {
            throw new InvalidOperationException("Defer reload until the current script callback returns.");
        }
        var previous = _module;
        var oldPanel = _panel;
        var nextState = new ScanState
        {
            Percent = _state.Percent,
            Samples = _state.Samples,
            Target = _state.Target,
            SignalMesh = _state.SignalMesh,
            OriginalMaterial = _state.OriginalMaterial
        };
        _assetProbe?.BeforeReload(previous.Game);
        var candidate = GameModule.Create(version);
        PanelSession? nextPanel = null;
        _world?.BeginAssetReload();
        try
        {
            if (_world != null)
            {
                _assetProbe?.Candidate(candidate.Game);
                var scripts = new ActorScripts(candidate, _world, evidence);
                scripts.Restore(oldScripts);
                // Opening a screen can synchronously spawn actors that call back into this session.
                Scripts = scripts;
            }
            if (oldPanel != null)
            {
                nextPanel = new PanelSession(oldPanel.Id, candidate.Game, nextState, null);
            }
        }
        catch
        {
            if (Scripts != oldScripts)
            {
                Scripts?.Revoke();
            }
            Scripts = oldScripts;
            _world?.EndAssetReload(commit: false);
            if (evidence != null)
            {
                _rejected = new WeakReference(candidate, trackResurrection: true);
            }
            candidate.Retire();
            throw;
        }

        _module = candidate;
        oldScripts?.Revoke();
        _world?.EndAssetReload(commit: true);
        _panel = nextPanel;
        _state = nextState;
        Scripts?.RecordReloads();
        oldPanel?.Dispose();
        if (evidence != null)
        {
            _retired.Add(new WeakReference(previous, trackResurrection: true));
        }
        previous.Retire();
    }

    // Probes collect only after the callback stack holding the old module has unwound.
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

    public void Dispose()
    {
        try
        {
            _world?.CancelAssetLoads();
            if (_panel != null)
            {
                DetachPanel(_panel.Id);
            }
            Scripts?.EndRemaining();
        }
        finally
        {
            Scripts = null;
            _module.Retire();
        }
    }
}
