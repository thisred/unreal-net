using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed class ActorScripts(GameModule module, ActorWorld world, string? evidence)
{
    private readonly record struct Key(ulong Actor, uint Component);

    private readonly Dictionary<Key, ActorScript> _active = [];
    private readonly List<Key> _restored = [];

    private ActorScript Create(string name, AActor owner)
    {
        var assembly = module.Screen.GetType().Assembly;
        var type = assembly.GetType(name, throwOnError: true)!;
        if (type.Assembly != assembly || !type.IsAssignableTo(typeof(ActorScript)) ||
            type.IsAbstract || type.ContainsGenericParameters)
        {
            throw new TypeLoadException($"Expected a concrete Orbit.Game actor script named '{name}'.");
        }
        var script = (ActorScript)Activator.CreateInstance(type)!;
        script.Owner = owner;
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
            var next = Create(old.GetType().FullName!, old.Owner);
            next.RestoreState(old.CaptureState());
            _active.Add(key, next);
            _restored.Add(key);
        }
        foreach (var script in _active.Values)
        {
            script.OnReload();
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

    internal int Dispatch(ulong owner, uint id, int operation, ReadOnlySpan<char> text, float deltaSeconds, int value)
    {
        var key = new Key(owner, id);
        if (operation == 0)
        {
            var actor = world.FindActor(new ActorId(owner));
            if (actor == null || _active.ContainsKey(key))
            {
                return -1;
            }
            var script = Create(text.ToString(), actor);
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
                throw;
            }
        }
        if (!_active.TryGetValue(key, out var current))
        {
            return -1;
        }
        switch (operation)
        {
            case 1:
                current.Tick(deltaSeconds);
                return 0;
            case 2:
                End(key, current, value);
                return 0;
            case 3:
                return current.OnEvent(text.ToString(), value);
            default:
                return -1;
        }
    }

    private void End(Key key, ActorScript script, int reason)
    {
        _active.Remove(key);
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

    private void Record(string action, Key key, ActorScript script)
    {
        if (evidence == null || script.CaptureState() is not ScanScriptState state)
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
            $"{action},{key.Actor},{key.Component},{module.Screen.Version},{state.Ticks},{state.Seconds:R},{state.Charge}\n"));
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
