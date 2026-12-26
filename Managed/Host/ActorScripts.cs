using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

internal sealed partial class ActorScripts(GameModule module, ActorWorld world)
{
    private readonly record struct Key(ulong Actor, uint Component);

    private readonly Dictionary<Key, ActorBehavior> _active = [];
    // Keep Type references in this module only so retired gameplay DLLs can unload.
    private readonly Dictionary<Type, bool> _tickOverrides = [];

    private bool HasTick(ActorBehavior script)
    {
        var type = script.GetType();
        if (_tickOverrides.TryGetValue(type, out bool enabled)) return enabled;
        // A "new Tick" can hide an inherited override. Only the virtual slot matters.
        for (var t = type; t != null && t != typeof(ActorBehavior); t = t.BaseType)
        {
            const System.Reflection.BindingFlags flags = System.Reflection.BindingFlags.Public |
                System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.DeclaredOnly;
            var method = t.GetMethod(nameof(ActorBehavior.Tick), 0, flags, null, [typeof(float)], null);
            if (method?.GetBaseDefinition().DeclaringType != typeof(ActorBehavior)) continue;
            enabled = true;
            break;
        }
        return _tickOverrides[type] = enabled;
    }

    internal unsafe void RefreshTicks()
    {
        // Only a committed update may resume a Tick suspended after an exception.
        // The native side validates each handle again in case an owner already retired.
        if (_active.Count == 0) return;
        var write = (delegate* unmanaged[Cdecl]<ulong, uint, int, uint, int>)world.Function(ActorWorld.WriteScriptValueSlot);
        foreach (var (key, script) in _active)
            write(key.Actor, key.Component, -3, HasTick(script) ? 1u : 0u);
    }
    // Only the generated actor class owns this slot. Arbitrary attached components are separate.
    internal Dictionary<ulong, AActor> Actors { get; } = [];
    internal ComponentScriptRegistry Components { get; } = new();
    private readonly ScriptBinder _binder = new(world);
    private ManagedObjectScope? _objects;
    internal ManagedObjectScope Objects => _objects ??= new(module.ResolveScript, _binder.BindObject);
    private readonly List<USubsystem> _subsystems = [];

    internal void ValidateSubsystems()
    {
        // Resolve the native instances without starting candidate gameplay.
        foreach (var type in module.SubsystemTypes())
            world.ResolveSubsystem(type);
    }

    internal void StartSubsystems(bool afterReload = false)
    {
        Objects.ActivateSubsystem = ActivateSubsystem;
        foreach (var type in module.SubsystemTypes())
        {
            try { world.ResolveSubsystem(type); }
            catch (Exception ex) when (afterReload) { ReportFailure(0, 0, 0, ex); }
        }
    }

    private void ActivateSubsystem(USubsystem instance)
    {
        // A local player can join after world startup. Register before callbacks to allow cross-lookups.
        foreach (var active in _subsystems)
            if (ReferenceEquals(instance, active)) return;
        _subsystems.Add(instance);
        instance.OnWorldStart();
    }

    internal void StopSubsystems()
    {
        if (_objects != null) _objects.ActivateSubsystem = null;
        // Teardown can occur after UE has removed the world or a new DLL has replaced all bindings.
        // Give each managed instance one opportunity to release its resources, even after a failed start.
        while (_subsystems.Count != 0)
        {
            var item = _subsystems[^1];
            _subsystems.RemoveAt(_subsystems.Count - 1);
            try { item.OnWorldStop(); }
            catch (Exception ex) { ReportFailure(0, 0, 2, ex); }
        }
    }
    private int _callbackDepth;

    internal bool IsDispatching
    {
        get { return _callbackDepth != 0; }
    }

    private ActorBehavior Create(string name, AActor owner, uint id)
    {
        var type = module.ResolveScript(name);
        if ((!type.IsAssignableTo(typeof(ActorScript)) && !type.IsAssignableTo(typeof(AActor)) &&
             !type.IsAssignableTo(typeof(UActorComponent))) ||
            type.IsAbstract || type.ContainsGenericParameters)
        {
            throw new TypeLoadException($"Expected a concrete actor script named '{name}' in the active module.");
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
        if (previous == null) return;
        // Validate living native instances before user callbacks. The previous registry stays intact for rollback.
        foreach (ulong key in previous.Objects.Keys)
        {
            if (world.ReadValue<NativeObjectKind>(ActorWorld.ObjectKindSlot, key) != NativeObjectKind.Invalid)
                world.GetObjectProxy<UObject>(key);
        }
        // Bind component keys before resolving [DefaultComponent] properties on their owners.
        // Every candidate is present before the first OnReload, regardless of native BeginPlay order.
        foreach (var (id, component) in previous.Components.Registrations)
            RestoreOne(new Key(component.NativeActor.Id.Key, id), component);
        foreach (var (key, old) in previous._active)
            if (old is not UActorComponent) RestoreOne(key, old);

        void RestoreOne(Key key, ActorBehavior old)
        {
            var next = Create(old.GetType().FullName!, old.NativeActor, key.Component);
            _active.Add(key, next);
            Register(key, next);
            if (old is UActorComponent previousComponent &&
                (next is not UActorComponent replacement || replacement.NativeKey != previousComponent.NativeKey))
                throw new InvalidDataException($"The component key changed during reload of {old.GetType().Name}.");
            next.RestoreState(old.CaptureState());
            TrackRestored(key);
        }
        foreach (var script in _active.Values)
        {
            using var scope = world.EnterCallback(script);
            script.OnReload();
        }
        // Allow GetScript and game framework queries once all peers are
        // restored. World and property writes are still blocked by IsReloading.
        foreach (var script in _active.Values) script.Access!.Enabled = true;
    }

    internal Action CaptureActivation()
    {
        var restored = _active.ToArray();
        return () => ReloadCommitted(restored);
    }

    private void ReloadCommitted(KeyValuePair<Key, ActorBehavior>[] restored)
    {
        // An activation callback can spawn or destroy a sibling synchronously.
        foreach (var (key, script) in restored)
        {
            if (!ReferenceEquals(_active.GetValueOrDefault(key), script)) continue;
            using var scope = world.EnterCallback(script);
            try { script.OnReloadCommitted(); }
            catch (Exception ex) { ReportFailure(key.Actor, key.Component, 0, ex); }
        }
    }

    internal void Revoke()
    {
        if (_objects != null) _objects.Writable = false;
        foreach (var (key, script) in _active.ToArray())
        {
            Retire(key, script);
        }
    }

    private void Register(Key key, ActorBehavior script)
    {
        if (script is AActor actor) Actors.Add(key.Actor, actor);
        if (script is UActorComponent component) Components.Add(key.Component, component);
    }

    private void Retire(Key key, ActorBehavior script)
    {
        if (script is AActor && ReferenceEquals(Actors.GetValueOrDefault(key.Actor), script))
            Actors.Remove(key.Actor);
        if (script is UActorComponent component) Components.Remove(component);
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
                Register(key, script);
                using var scope = world.EnterCallback(script);
                script.BeginPlay();
                if (!_active.ContainsKey(key))
                {
                    return -1;
                }
                Record("BeginPlay", key, script);
                // Older native hosts accept any nonnegative Begin result.
                return HasTick(script) ? 0 : 1;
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
            // A generated UObject can first enter C# from a Blueprint. Resolve it in this
            // module only, including while a replacement world is being prepared or retired.
            if (id != 0 || (operation != -2 && operation < 4) ||
                _objects is not { Writable: true } || !ReferenceEquals(world.ObjectScope, _objects) ||
                world.GetObjectProxy<UObject>(owner) is not { Access: { } access } instance)
                return Unbound(operation);
            using var scope = world.EnterCallback();
            return DispatchCall(instance.Calls, access, operation, value, frame);
        }
        if (operation == 1)
        {
            world.DispatchTick(current, deltaSeconds);
            return 0;
        }
        if (operation == 2)
        {
            End(key, current, value);
            return 0;
        }
        using var callback = world.EnterCallback(current);
        switch (operation)
        {
            case -1 when current is AActor actor:
                float taken = actor.TakeDamage(deltaSeconds);
                if (!float.IsFinite(taken))
                {
                    throw new InvalidOperationException("TakeDamage returned a non-finite value.");
                }
                return BitConverter.SingleToInt32Bits(taken);
            case 3:
                return current.OnEvent(text.ToString(), value);
            default:
                return current.Access == null ? Unbound(operation) : DispatchCall(current.Calls, current.Access, operation, value, frame);
        }
    }

    // Scalar UFunctions can legitimately return any int, including -1. Invalid
    // routes must go through the callback error channel, never the business value.
    private static int Unbound(int operation) => operation >= 4 || operation == -2
        ? throw new InvalidOperationException("The script receiver is not bound in this world.")
        : -1;

    private static int DispatchCall(Delegate?[] calls, ScriptAccess access, int operation, int value, nint frame)
    {
        if (operation != -2)
        {
            int slot = operation - 4;
            if ((uint)slot < (uint)calls.Length && calls[slot] is Func<int, int> scalar) return scalar(value);
            return operation >= 4 ? throw new MissingMethodException($"No scalar script function in slot {slot}.") : -1;
        }
        if (frame == 0 || (uint)value >= (uint)calls.Length) return -1;
        if (calls[value] is Action<ScriptCall> call)
        {
            using var arguments = access.BorrowCall(frame);
            call(arguments);
            return 0;
        }
        if (calls[value] is Action<ScriptFrame> legacy)
        {
            using var arguments = new ScriptFrame(access, frame);
            legacy(arguments);
            return 0;
        }
        return -1;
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

    internal string ReportFailure(ulong owner, uint id, int operation, Exception error)
    {
        string detail = $"Script {owner}/{id} callback {operation} failed: {error}";
        bool handled = false;
        WriteFailure(detail, ref handled);
        if (!handled) Console.Error.WriteLine(detail);
        return detail;
    }
}
