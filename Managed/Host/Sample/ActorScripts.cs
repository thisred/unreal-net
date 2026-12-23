using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed partial class ActorScripts
{
    private readonly string? _evidence = WorldSession.EvidencePath();
    private readonly List<Key> _restored = [];

    partial void TrackRestored(Key key)
    {
        _restored.Add(key);
    }

    internal void RecordReloads()
    {
        foreach (var key in _restored)
        {
            if (_active.TryGetValue(key, out var script))
            {
                using var scope = world.EnterCallback(script);
                Record("Reload", key, script);
            }
        }
        _restored.Clear();
    }

    partial void Record(string action, Key key, ActorBehavior script)
    {
        if (_evidence == null)
        {
            return;
        }
        var snapshot = script.CaptureState();
        if (snapshot is MonsterState monster)
        {
            if (action == "BeginPlay" && script is AActor started)
            {
                WorldTimeProbe.Begin(_evidence, started);
            }
            if (action == "Reload" && script is AActor actor)
            {
                WorldTimeProbe.Track(_evidence, actor, module.Game.Version);
                _ = AsyncAssetProbe.ObserveMonsterAsync(_evidence, actor, module.Game.Version);
            }
            if (action == "BeginPlay" && script.NativeActor.ActorHasTag("OrbitPlacedMonster"))
            {
                File.WriteAllText(Path.Combine(_evidence, "placed.txt"), key.Actor.ToString());
            }
            var path = Path.Combine(_evidence, "monsters.csv");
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
        var file = Path.Combine(_evidence, "scripts.csv");
        if (!File.Exists(file))
        {
            File.WriteAllText(file, "Event,Actor,ScriptId,Version,Ticks,Seconds,Charge\n");
        }
        File.AppendAllText(file, FormattableString.Invariant(
            $"{action},{key.Actor},{key.Component},{module.Game.Version},{state.Ticks},{state.Seconds:R},{state.Charge}\n"));
    }

    partial void WriteFailure(string detail, ref bool handled)
    {
        if (_evidence != null)
        {
            File.AppendAllText(Path.Combine(_evidence, "script-errors.txt"), detail + Environment.NewLine);
            handled = true;
        }
    }
}
