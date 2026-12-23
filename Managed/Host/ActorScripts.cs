using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed class ActorScripts(GameModule module, ActorWorld world, string? evidence)
{
    private readonly record struct Key(ulong Actor, uint Component);

    private readonly Dictionary<Key, ActorBehavior> _active = [];
    private readonly ScriptBinder _binder = new(world);
    private readonly List<Key> _restored = [];
    private int _callbackDepth;

    internal bool IsDispatching
    {
        get { return _callbackDepth != 0; }
    }

    private ActorBehavior Create(string name, AActor owner, uint id)
    {
        var assembly = module.Game.GetType().Assembly;
        var type = assembly.GetType(name, throwOnError: true)!;
        if (type.Assembly != assembly || (!type.IsAssignableTo(typeof(ActorScript)) && !type.IsAssignableTo(typeof(AActor))) ||
            type.IsAbstract || type.ContainsGenericParameters)
        {
            throw new TypeLoadException($"Expected a concrete Orbit.Game actor script named '{name}'.");
        }
        var script = (ActorBehavior)Activator.CreateInstance(type)!;
        script.Attach(owner);
        _binder.Bind(script, id);
        return script;
    }

    internal void Restore(ActorScripts? previous)
    {
        if (previous == null)
        {
            return;
        }
        foreach (var (key, old) in previous._active)
        {
            var next = Create(old.GetType().FullName!, old.NativeActor, key.Component);
            next.RestoreState(old.CaptureState());
            _active.Add(key, next);
            _restored.Add(key);
        }
        foreach (var script in _active.Values)
        {
            script.OnReload();
        }
        foreach (var script in _active.Values)
        {
            script.Access!.Enabled = true;
        }
    }

    internal void Revoke()
    {
        foreach (var script in _active.Values)
        {
            script.Access = null;
        }
    }

    internal void RecordReloads()
    {
        foreach (var key in _restored)
        {
            if (_active.TryGetValue(key, out var script))
            {
                Record("Reload", key, script);
            }
        }
        _restored.Clear();
    }

    internal int Dispatch(ulong owner, uint id, int operation, ReadOnlySpan<char> text, float deltaSeconds, int value, nint frame)
    {
        _callbackDepth++;
        try
        {
            return DispatchCore(owner, id, operation, text, deltaSeconds, value, frame);
        }
        finally
        {
            _callbackDepth--;
        }
    }

    private int DispatchCore(ulong owner, uint id, int operation, ReadOnlySpan<char> text, float deltaSeconds, int value, nint frame)
    {
        var key = new Key(owner, id);
        if (operation == 0)
        {
            var actor = world.FindActor(new ActorId(owner));
            if (actor == null || _active.ContainsKey(key))
            {
                return -1;
            }
            var script = Create(text.ToString(), actor, id);
            script.Access!.Enabled = true;
            _active.Add(key, script);
            try
            {
                script.BeginPlay();
                if (!_active.ContainsKey(key))
                {
                    return -1;
                }
                Record("BeginPlay", key, script);
                return 0;
            }
            catch
            {
                _active.Remove(key);
                script.Access = null;
                throw;
            }
        }
        if (!_active.TryGetValue(key, out var current))
        {
            return -1;
        }
        switch (operation)
        {
            case -2:
                if (frame == 0 || (uint)value >= (uint)current.FrameCalls.Length ||
                    current.FrameCalls[value] is not { } invoke || current.Access is not { } access)
                {
                    return -1;
                }
                using (var arguments = new ScriptFrame(access, frame))
                {
                    invoke(arguments);
                }
                return 0;
            case -1 when current is AActor actor:
                float taken = actor.TakeDamage(deltaSeconds);
                if (!float.IsFinite(taken))
                {
                    throw new InvalidOperationException("TakeDamage returned a non-finite value.");
                }
                return BitConverter.SingleToInt32Bits(taken);
            case 1:
                current.Tick(deltaSeconds);
                return 0;
            case 2:
                End(key, current, value);
                return 0;
            case 3:
                return current.OnEvent(text.ToString(), value);
            default:
                int index = operation - 4;
                return (uint)index < (uint)current.Calls.Length ? current.Calls[index](value) : -1;
        }
    }

    private void End(Key key, ActorBehavior script, int reason)
    {
        _active.Remove(key);
        script.Access = null;
        script.EndPlay(reason);
        Record(reason < 0 ? "Detached" : "EndPlay", key, script);
    }

    internal void EndRemaining()
    {
        // UE can transfer world teardown to the engine after the bridge has detached.
        foreach (var (key, script) in _active.ToArray())
        {
            if (!_active.ContainsKey(key))
            {
                continue;
            }
            try
            {
                End(key, script, -1);
            }
            catch (Exception ex)
            {
                ReportFailure(key.Actor, key.Component, 2, ex);
            }
        }
    }

    private void Record(string action, Key key, ActorBehavior script)
    {
        if (evidence == null)
        {
            return;
        }
        var snapshot = script.CaptureState();
        if (snapshot is MonsterState monster)
        {
            if (action == "Reload" && script is AActor actor)
            {
                _ = AsyncAssetProbe.ObserveMonsterAsync(evidence, actor, module.Game.Version);
            }
            if (action == "BeginPlay" && script.NativeActor.ActorHasTag("OrbitPlacedMonster"))
            {
                File.WriteAllText(Path.Combine(evidence, "placed.txt"), key.Actor.ToString());
            }
            var path = Path.Combine(evidence, "monsters.csv");
            if (!File.Exists(path))
            {
                File.WriteAllText(path, "Event,Actor,Version,Ticks,Health,Begins,Reloads\n");
            }
            File.AppendAllText(path, FormattableString.Invariant(
                $"{action},{key.Actor},{module.Game.Version},{monster.Ticks},{monster.LastObservedHealth},{monster.Begins},{monster.Reloads}\n"));
            return;
        }
        if (snapshot is not ScanScriptState state)
        {
            return;
        }
        if (state.Playing != (action is "BeginPlay" or "Reload"))
        {
            throw new InvalidOperationException("Scan script reported an inconsistent lifecycle.");
        }
        var file = Path.Combine(evidence, "scripts.csv");
        if (!File.Exists(file))
        {
            File.WriteAllText(file, "Event,Actor,ScriptId,Version,Ticks,Seconds,Charge\n");
        }
        File.AppendAllText(file, FormattableString.Invariant(
            $"{action},{key.Actor},{key.Component},{module.Game.Version},{state.Ticks},{state.Seconds:R},{state.Charge}\n"));
    }

    internal void ReportFailure(ulong owner, uint id, int operation, Exception error)
    {
        string detail = $"Script {owner}/{id} callback {operation} failed: {error}";
        if (evidence != null)
        {
            File.AppendAllText(Path.Combine(evidence, "script-errors.txt"), detail + Environment.NewLine);
        }
        else
        {
            Console.Error.WriteLine(detail);
        }
    }
}
