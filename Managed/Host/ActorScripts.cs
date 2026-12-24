using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed partial class ActorScripts(GameModule module, ActorWorld world)
{
    private readonly record struct Key(ulong Actor, uint Component);

    private readonly Dictionary<Key, ActorBehavior> _active = [];
    // Only the generated actor class owns this slot. Arbitrary attached components are separate.
    internal Dictionary<ulong, AActor> Actors { get; } = [];
    private readonly ScriptBinder _binder = new(world);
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
        try
        {
            _binder.Bind(script, id);
            return script;
        }
        catch
        {
            script.Retire();
            throw;
        }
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
            _active.Add(key, next);
            if (next is AActor actor) Actors.Add(key.Actor, actor);
            next.RestoreState(old.CaptureState());
            TrackRestored(key);
        }
        foreach (var script in _active.Values)
        {
            using var scope = world.EnterCallback(script);
            script.OnReload();
        }
        foreach (var script in _active.Values)
        {
            script.Access!.Enabled = true;
        }
    }

    internal void Revoke()
    {
        foreach (var (key, script) in _active.ToArray())
        {
            Retire(key, script);
        }
    }

    private void Retire(Key key, ActorBehavior script)
    {
        if (script is AActor) Actors.Remove(key.Actor);
        try
        {
            script.Retire();
        }
        catch (AggregateException ex)
        {
            ReportFailure(key.Actor, key.Component, 2, ex);
        }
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
                if (script is AActor instance) Actors.Add(owner, instance);
                using var scope = world.EnterCallback(script);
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
                Retire(key, script);
                throw;
            }
        }
        if (!_active.TryGetValue(key, out var current))
        {
            return -1;
        }
        if (operation == 2)
        {
            End(key, current, value);
            return 0;
        }
        using var callback = world.EnterCallback(current);
        switch (operation)
        {
            case -2:
                if (frame == 0 || (uint)value >= (uint)current.FrameCalls.Length ||
                    current.FrameCalls[value] is not { } invoke || current.Access is not { } access)
                {
                    return -1;
                }
                if (invoke is Action<ScriptCall> call)
                {
                    using var arguments = access.BorrowCall(frame);
                    call(arguments);
                }
                else
                {
                    using var arguments = new ScriptFrame(access, frame);
                    ((Action<ScriptFrame>)invoke)(arguments);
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
        Retire(key, script);
        using var scope = world.EnterCallback(script);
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

    partial void TrackRestored(Key key);
    partial void Record(string action, Key key, ActorBehavior script);
    partial void WriteFailure(string detail, ref bool handled);

    internal void ReportFailure(ulong owner, uint id, int operation, Exception error)
    {
        string detail = $"Script {owner}/{id} callback {operation} failed: {error}";
        bool handled = false;
        WriteFailure(detail, ref handled);
        if (!handled)
        {
            Console.Error.WriteLine(detail);
        }
    }
}
