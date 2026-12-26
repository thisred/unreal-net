using System.Runtime.CompilerServices;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed partial class WorldSession
{
    private readonly ActorWorld? _world = WidgetHandle.World;
    private GameModule _module = GameModule.CreateInitial();
    internal ActorScripts? Scripts { get; private set; }

    private void UseBindings(ActorScripts? scripts)
    {
        if (_world == null) return;
        _world.ActorScripts = scripts?.Actors;
        _world.ComponentScripts = scripts?.Components;
        _world.ObjectScope = scripts?.Objects;
    }

    internal void Start()
    {
        try
        {
            StartGame();
            _module.FinishStartup(true);
        }
        catch
        {
            // Gameplay may already have changed the world. Only roll back on a fresh start.
            _module.FinishStartup(false);
            throw;
        }
    }

    private void StartGame()
    {
        using var scope = _world?.EnterCallback();
        if (_world != null)
        {
#if ORBIT_STANDALONE
            if (GameplayCatalog.Current is { } catalog)
            {
                _world.TravelToFeature = id => catalog.Travel(_world, id);
                _world.DownloadGameplayFeature = (id, uri, progress, token) =>
                    catalog.Download(_world, id, uri, progress, token);
            }
#endif
            Scripts = new ActorScripts(_module, _world);
            Scripts.Objects.Writable = true;
            UseBindings(Scripts);
            Scripts.StartSubsystems();
            _module.Game.StartWorld(_world);
        }
        Started();
    }

    internal void Tick(bool collected)
    {
        if (_world == null)
        {
            return;
        }
        _world.ObjectScope?.Sweep(_world, collected);
        var overlapError = _world.PumpOverlaps();
        var inputError = _world.PumpInputActions();
        _world.PumpGameTime();
        _world.PumpAssetLoads();
        AfterTick(_world);
        (overlapError ?? inputError)?.Throw();
    }

#if ORBIT_EDITOR
    internal int UpdateMethods(int slot)
    {
        if (Scripts is { IsDispatching: true })
            throw new InvalidOperationException("Defer the method update until the script callback returns.");
        int status = _module.UpdateMethods(slot);
        if (status == 0) Scripts?.RefreshTicks();
        return status;
    }
#endif

    [MethodImpl(MethodImplOptions.NoInlining)]
    internal void Reload(int version)
    {
        if (_module.IsFeature)
            throw new InvalidOperationException("Exit the gameplay world before replacing a package.");
        var oldScripts = Scripts;
        if (oldScripts is { IsDispatching: true })
        {
            throw new InvalidOperationException("Defer reload until the current script callback returns.");
        }
        var previous = _module;
        BeforeReload(previous.Game);
        var candidate = GameModule.Create(version);
        ActorScripts? nextScripts = null;
        Action? commit = null;
        bool started = false;
        try
        {
            _world?.BeginReload();
            started = true;
            using var scope = _world?.EnterCallback();
            if (_world != null)
            {
                nextScripts = new ActorScripts(candidate, _world);
                UseBindings(nextScripts);
                CandidateLoaded(candidate.Game);
                nextScripts.Restore(oldScripts);
                // New game code can synchronously spawn actors that call back into this session.
                Scripts = nextScripts;
                nextScripts.StartSubsystems();
                candidate.Game.OnWorldReload(_world);
            }
            PrepareCommit(candidate.Game, ref commit);
        }
        catch
        {
            nextScripts?.StopSubsystems();
            nextScripts?.Revoke();
            Scripts = oldScripts;
            UseBindings(oldScripts);
            if (started)
            {
                _world?.EndReload(commit: false);
            }
            Rejected(candidate);
            candidate.Retire();
            throw;
        }

        _module = candidate;
        oldScripts?.StopSubsystems();
        oldScripts?.Revoke();
        _world?.EndReload(commit: true);
        try
        {
            nextScripts?.RefreshTicks();
            commit?.Invoke();
            Committed(previous);
        }
        finally
        {
            previous.Retire();
        }
    }

    internal void Stop(int remaining)
    {
        try
        {
            try
            {
                Stopping(remaining);
            }
            finally
            {
                _world?.CancelPendingWork();
                ReleaseViews();
                try { Scripts?.EndRemaining(); }
                finally { Scripts?.StopSubsystems(); }
            }
        }
        finally
        {
            Scripts = null;
            if (_world != null)
            {
                _world.TravelToFeature = null;
                _world.DownloadGameplayFeature = null;
                UseBindings(null);
            }
            _module.Retire();
        }
    }

    partial void Started();
    partial void AfterTick(ActorWorld world);
    partial void BeforeReload(IGameEntry current);
    partial void CandidateLoaded(IGameEntry candidate);
    partial void PrepareCommit(IGameEntry candidate, ref Action? commit);
    partial void Rejected(GameModule candidate);
    partial void Committed(GameModule previous);
    partial void Stopping(int remaining);
    partial void ReleaseViews();
}
