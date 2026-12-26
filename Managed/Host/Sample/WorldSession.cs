using System.Runtime.CompilerServices;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed partial class WorldSession
{
    private readonly string? _probe = Environment.GetEnvironmentVariable("ORBIT_PROBE");
    private readonly string? _evidence = EvidencePath();
    private readonly TypedBindingProbe? _typedProbe;
    private AsyncAssetProbe? _assetProbe;
    private bool _verifyAppearance;
    private readonly List<WeakReference> _retired = [];
    private WeakReference? _rejected;
    private int _verified;
    private int _attempt;
    private ScanState _state = new();
    private PanelSession? _panel;

    internal WorldSession()
    {
        _typedProbe = _probe == null ? null : new();
    }

    internal static string? EvidencePath()
    {
        return Environment.GetEnvironmentVariable("ORBIT_PROBE") ?? Environment.GetEnvironmentVariable("ORBIT_MONSTER_PROBE");
    }

    partial void Started()
    {
        if (_probe != null && _world != null)
        {
            _assetProbe = new AsyncAssetProbe(_probe, _world);
            _assetProbe.Start();
        }
        if (_evidence != null)
        {
            ReadbackProbe.WriteRuntime(_evidence);
        }
    }

    internal void AttachPanel(uint id)
    {
        if (id == 0 || _panel != null)
        {
            throw new InvalidOperationException("Expected a fresh panel id and an idle UI.");
        }
        WidgetHandle.SelectPanel(id);
        using var scope = _world?.EnterCallback();
        try
        {
            _panel = new PanelSession(id, _module.Game, _state, _probe);
            if (_probe != null)
            {
                ReadbackProbe.VerifyPanel(_panel.View);
                if (_world != null)
                {
                    ActorProbe.VerifyBindings(_probe, _world, _state.Target!);
                    ComponentProbe.VerifyBindings(_probe, _world, _state.Target!, _state.SignalMesh!);
                    TypedBindingProbe.VerifyBindings(_probe, _world, _state);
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
        using var scope = _world?.EnterCallback();
        var panel = _panel ?? throw new InvalidOperationException("No active panel.");
        var previousTarget = _state.Target;
        var previousMesh = _state.SignalMesh;
        var previousOriginal = _state.OriginalMaterial;
        bool expired = _probe != null && previousTarget != null && !previousTarget.IsValid();
        var previousModule = _module;
        if (panel.Dispatch(slot, signal))
        {
            var gate = _probe != null && _world != null ? WorldTimeProbe.StartLateWorker(_world, _probe, ++_attempt) : null;
            try
            {
                Reload(_module.Game.Version == 1 ? 2 : 1);
            }
            catch (Exception ex) when (ReferenceEquals(previousModule, _module))
            {
                panel.Reject(ex);
            }
            finally
            {
                gate?.SetResult();
            }
        }
        if (_probe != null)
        {
            using var verifyScope = _world?.EnterCallback();
            ReadbackProbe.VerifyPanel(_panel!.View);
            if (_world != null)
            {
                bool changed = !ReferenceEquals(previousModule, _module);
                ActorProbe.VerifyTransition(_probe, _world, previousTarget!, _state.Target!, changed, expired);
                ComponentProbe.VerifyTransition(_probe, previousMesh!, _state.Target!, _state.SignalMesh!, changed, expired);
                if (changed)
                {
                    _verifyAppearance = true;
                    _typedProbe!.VerifySwap(_probe, _state, previousOriginal, _module.Game.Version);
                }
            }
        }
    }

    partial void AfterTick(ActorWorld world)
    {
        if (_verifyAppearance && !world.HasPendingAssets)
        {
            AssetProbe.VerifySwap(world, _state.SignalMesh!, _module.Game.Version);
            _verifyAppearance = false;
        }
    }

    partial void Stopping(int remaining)
    {
        _assetProbe?.Stopped(remaining);
    }

    partial void ReleaseViews()
    {
        if (_panel != null)
        {
            DetachPanel(_panel.Id);
        }
    }

    partial void BeforeReload(IGameEntry current)
    {
        _assetProbe?.BeforeReload(current);
    }

    partial void CandidateLoaded(IGameEntry candidate)
    {
        _assetProbe?.Candidate(candidate);
    }

    partial void PrepareCommit(IGameEntry candidate, ref Action? commit)
    {
        var oldPanel = _panel;
        if (oldPanel == null)
        {
            return;
        }
        var nextState = new ScanState
        {
            Percent = _state.Percent,
            Samples = _state.Samples,
            Target = _state.Target,
            SignalMesh = _state.SignalMesh,
            OriginalMaterial = _state.OriginalMaterial
        };
        var nextPanel = new PanelSession(oldPanel.Id, candidate, nextState, null, activate: false);
        commit = () =>
        {
            _panel = nextPanel;
            _state = nextState;
            try { oldPanel.Dispose(); }
            finally { nextPanel.Activate(); }
        };
    }

    partial void Rejected(GameModule candidate)
    {
        if (_evidence != null)
        {
            _rejected = new WeakReference(candidate, trackResurrection: true);
        }
    }

    partial void Committed(GameModule previous)
    {
        Scripts?.RecordReloads();
        if (_evidence != null)
        {
            _retired.Add(new WeakReference(previous, trackResurrection: true));
        }
    }

    // Probes collect only after the callback stack holding the old module has unwound.
    internal void VerifyUnloads()
    {
        if (_evidence != null && _rejected != null)
        {
            ReadbackProbe.VerifyRejection(_evidence, _rejected);
            _rejected = null;
        }
        if (_evidence != null && _retired.Count > _verified)
        {
            ReadbackProbe.VerifyUnloads(_evidence, _retired);
            _verified = _retired.Count;
        }
    }
}
