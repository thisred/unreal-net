using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

// Compiled into the temporary SDK host only, with a tiny game and a native table stand-in.
internal sealed partial class ActorScripts
{
    private sealed class Idle : AActor
    {
        public USceneComponent Required(string name) => GetBoundComponent<USceneComponent>(name);
    }
    private sealed class Hidden : AActor
    {
        public new void Tick(float deltaSeconds) => throw new InvalidOperationException();
    }
    private class Ticking : AActor
    {
        internal int Count;
        internal Action? OnTick;
        public override void Tick(float deltaSeconds)
        {
            if (deltaSeconds != 0.5f) throw new InvalidDataException("Incorrect delta.");
            ++Count;
            OnTick?.Invoke();
        }
    }
    private sealed class Inherited : Ticking;
    private sealed class Part : UActorComponent;
    private sealed class Behavior : ActorScript<int>;

    private static readonly List<(ulong Actor, uint Component, int Slot, uint Tick)> Writes = [];

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int FindComponent(ulong actor, char* name, int size, ulong* result)
    {
        *result = new ReadOnlySpan<char>(name, size) switch
        {
            "Camera" => 1UL << 32 | 1,
            "Hitch" => 1UL << 32 | 2,
            "Foreign" => 2UL << 32 | 3,
            _ => 0
        };
        return actor == (1UL << 32 | 0x80000001) ? 0 : -1;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int ComponentKind(ulong key, ushort* result)
    {
        *result = (uint)key == 1 ? ComponentTypes.Kind<UCameraComponent>() : ComponentTypes.Kind<UPhysicsHandleComponent>();
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int ClassPath(ulong key, char* path, int capacity)
    {
        const string type = "/Script/OrbitBridge.Idle";
        type.AsSpan().CopyTo(new Span<char>(path, capacity));
        return type.Length;
    }

    private static void CheckComponentBindings(Idle script)
    {
        if (script.Required("Camera") is not UCameraComponent lens ||
            !ReferenceEquals(lens, script.FindComponentByName<UCameraComponent>("Camera")) ||
            script.FindComponentByName<UActorComponent>("Hitch") is not UPhysicsHandleComponent ||
            script.FindComponentByName<USceneComponent>("Missing") != null)
            throw new InvalidDataException("Named component identity, native subtype or optional lookup failed.");
        try { script.Required("Missing"); throw new InvalidDataException("A required component was missing."); }
        catch (InvalidOperationException e) when (e.Message.Contains("Idle.Missing")) { }
        try { script.FindComponentByName<USceneComponent>("Hitch"); throw new InvalidDataException("Wrong scene type."); }
        catch (InvalidCastException e) when (e.Message.Contains("Idle.Hitch")) { }
        try { script.Required("Foreign"); throw new InvalidDataException("Cross-world component accepted."); }
        catch (InvalidOperationException e) when (e.Message.Contains("outside the current world")) { }
        Console.WriteLine("PASS  named native component lookup, proxy identity, missing, incompatible and cross-world components.");
    }

    private static void CheckScriptRetirement(ActorWorld world, AActor proxy)
    {
        static void Reject(Action action)
        {
            try { action(); }
            catch (ObjectDisposedException) { return; }
            throw new InvalidDataException("An outgoing script accessed its replacement's owner.");
        }
        static ManagedObjectScope Scope() => new(_ => throw new NotSupportedException(),
            (_, _, _) => throw new NotSupportedException());

        var original = world.ObjectScope = Scope();
        var part = new Part();
        var behavior = new Behavior();
        part.Attach(proxy);
        behavior.Attach(proxy);
        part.Access = new ScriptAccess(world, proxy.Id.Key, 3, [], []);
        behavior.Access = new ScriptAccess(world, proxy.Id.Key, 4, [], []);
        void CheckOwners()
        {
            if (part.Owner != proxy || behavior.Owner != proxy)
                throw new InvalidDataException("A live script lost its owner.");
        }
        CheckOwners();
        world.ObjectScope = Scope();
        Reject(() => _ = part.Owner);
        Reject(() => _ = behavior.Owner);
        world.ObjectScope = original; // A rejected candidate must restore access.
        CheckOwners();
        int canceled = 0;
        part.LifetimeToken.Register(() => { Reject(() => _ = part.Owner); canceled++; });
        behavior.LifetimeToken.Register(() => { Reject(() => _ = behavior.Owner); canceled++; });
        part.Retire();
        behavior.Retire();
        if (canceled != 2 || proxy.FindComponentByName<UCameraComponent>("Camera") == null)
            throw new InvalidDataException("Retiring scripts invalidated the stable UE actor.");
        world.ObjectScope = null;
        Console.WriteLine("PASS  component and ActorScript owners across reload, rollback and retirement.");
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int Write(ulong actor, uint component, int slot, uint tick)
    {
        Writes.Add((actor, component, slot, tick));
        return 0;
    }

    public static unsafe void Main()
    {
        const ulong actor = (1UL << 32) | 0x80000001;
        var functions = new nint[ActorWorld.FunctionCount];
        functions[ActorWorld.WriteScriptValueSlot] = (nint)(delegate* unmanaged[Cdecl]<ulong, uint, int, uint, int>)&Write;
        functions[ActorWorld.FindNamedComponentSlot] = (nint)(delegate* unmanaged[Cdecl]<ulong, char*, int, ulong*, int>)&FindComponent;
        functions[ActorWorld.ComponentKindSlot] = (nint)(delegate* unmanaged[Cdecl]<ulong, ushort*, int>)&ComponentKind;
        functions[ActorWorld.GetActorClassPathSlot] = (nint)(delegate* unmanaged[Cdecl]<ulong, char*, int, int>)&ClassPath;
        var world = new ActorWorld(1, functions);
        var proxy = new AActor(world, new ActorId(actor));
        CheckScriptRetirement(world, proxy);
        var scripts = new ActorScripts(null!, world);
        var active = new Inherited();
        var idle = new Idle();
        active.Attach(proxy);
        idle.Attach(proxy);
        idle.Access = new ScriptAccess(world, actor, 2, [], []);
        CheckComponentBindings(idle);
        scripts._active.Add(new Key(actor, 1), active);
        scripts._active.Add(new Key(actor, 2), idle);
        if (scripts.HasTick(idle) || scripts.HasTick(new Hidden()) || !scripts.HasTick(active))
            throw new InvalidDataException("Tick override discovery failed.");
        scripts.RefreshTicks();
        if (Writes.Count != 2 || !Writes.Contains((actor, 1, -3, 1)) || !Writes.Contains((actor, 2, -3, 0)))
            throw new InvalidDataException("Reload did not refresh per-component Tick policies.");

        void Tick()
        {
            if (scripts.Dispatch(actor, 1, 1, [], 0.5f, 0, 0) != 0)
                throw new InvalidDataException("Tick dispatch failed.");
        }
        for (int i = 0; i < 10_000; i++) Tick();
        long before = GC.GetAllocatedBytesForCurrentThread();
        for (int i = 0; i < 100_000; i++) Tick();
        long allocated = GC.GetAllocatedBytesForCurrentThread() - before;
        if (allocated != 0 || active.Count != 110_000)
            throw new InvalidDataException($"Tick dispatched {active.Count} times and allocated {allocated} bytes after warmup.");

        var ambient = new AsyncLocal<int> { Value = 42 };
        ExecutionContext? captured = null;
        active.OnTick = () =>
        {
            if (ambient.Value != 42) throw new InvalidDataException("Tick used stale ambient state.");
            captured = ExecutionContext.Capture();
            throw new ApplicationException("expected");
        };
        try { Tick(); throw new InvalidDataException("Tick swallowed an exception."); }
        catch (ApplicationException ex) when (ex.Message == "expected") { }
        active.Retire();
        if (scripts.IsDispatching || world.SwitchToGameThreadAsync().IsCanceled || active.TickScope != null)
            throw new InvalidDataException("Failed Tick leaked its script context.");
        ExecutionContext.Run(captured!, _ =>
        {
            if (!world.SwitchToGameThreadAsync().IsCanceled)
                throw new InvalidDataException("Captured Tick work outlived the actor.");
        }, null);
        idle.Calls = [new Func<int, int>(value => value),
            new Func<int, int>(_ => throw new ApplicationException("test callback"))];
        Entry.VerifyScriptFailures(scripts, actor);
        idle.Retire();
        try { idle.Required("Camera"); throw new InvalidDataException("A retired actor read its bound component."); }
        catch (ObjectDisposedException) { }
        Console.WriteLine("PASS  Tick override discovery, reload flags, zero allocations, exception and lifetime isolation.");
        WorldSession.VerifyReload(functions, actor);
    }
}

// The dispatch probe supplies its own registry. The reload probe uses the
// packaged loader, script binder, update logic and a separate game assembly.
internal sealed partial class WorldSession
{
    internal WorldSession() { }
    private WorldSession(ActorWorld world) => _world = world;

    private static ulong _schema;
    private const ulong SubsystemKey = 1UL << 32 | 0x90000001;
    private const string SubsystemName = "ReloadProbe.UProbeSubsystem";
    private static ulong _subsystemSchema;
    private static ulong _frame;
    private static int _spawned;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int ReadScript(ulong key, uint component, int slot, ulong* result)
    {
        *result = key == SubsystemKey ? _subsystemSchema : _schema;
        return slot == -1 ? 0 : -1;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int FindSubsystem(uint mount, char* route, int length, ulong* key)
    {
        *key = SubsystemKey;
        return new ReadOnlySpan<char>(route, length).SequenceEqual("subsystem:world:" + SubsystemName) ? 0 : -4;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int ObjectType(ulong key, char* output, int capacity)
    {
        SubsystemName.AsSpan().CopyTo(new Span<char>(output, capacity));
        return SubsystemName.Length;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int ObjectKind(ulong key, NativeObjectKind* result)
    {
        *result = NativeObjectKind.ManagedObject;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int ReadClock(uint mount, ulong* frame, double* time)
    {
        *frame = ++_frame;
        *time = _frame;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int Valid(ulong key, byte* result) { *result = 1; return 0; }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int Kind(ulong key, byte* result) { *result = 0; return 0; }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int Spawn(uint mount, FVector* position, ulong* key)
    {
        *key = (ulong)mount << 32 | (uint)++_spawned;
        return 0;
    }

    internal static unsafe void VerifyReload(nint[] functions, ulong actor)
    {
        functions[ActorWorld.ReadScriptValueSlot] = (nint)(delegate* unmanaged[Cdecl]<ulong, uint, int, ulong*, int>)&ReadScript;
        functions[ActorWorld.ReadWorldClockSlot] = (nint)(delegate* unmanaged[Cdecl]<uint, ulong*, double*, int>)&ReadClock;
        functions[ActorWorld.NewManagedObjectSlot] = (nint)(delegate* unmanaged[Cdecl]<uint, char*, int, ulong*, int>)&FindSubsystem;
        functions[ActorWorld.ObjectKindSlot] = (nint)(delegate* unmanaged[Cdecl]<ulong, NativeObjectKind*, int>)&ObjectKind;
        functions[ActorWorld.ReadManagedObjectTypeSlot] = (nint)(delegate* unmanaged[Cdecl]<ulong, char*, int, int>)&ObjectType;
        functions[ActorWorld.ActorIsValidSlot] = (nint)(delegate* unmanaged[Cdecl]<ulong, byte*, int>)&Valid;
        functions[ActorWorld.PlayerActorKindSlot] = (nint)(delegate* unmanaged[Cdecl]<ulong, byte*, int>)&Kind;
        functions[ActorWorld.SpawnTargetPointSlot] = (nint)(delegate* unmanaged[Cdecl]<uint, FVector*, ulong*, int>)&Spawn;
        var world = new ActorWorld(1, functions);
        var session = new WorldSession(world);
        _subsystemSchema = new ScriptSurface(session._module.ResolveScript(SubsystemName)).Schema;
        session.Start();
        var old = session.Scripts!;
        const string name = "ReloadProbe.AProbe";
        _schema = new ScriptSurface(session._module.ResolveScript(name)).Schema;
        if (old.Dispatch(actor, 0, 0, name, 0, 0, 0) < 0)
            throw new InvalidDataException("The initial script failed to start.");
        var lifetime = old.Actors[actor].LifetimeToken;
        var pending = world.NextFrameAsync();
        string root = AppContext.BaseDirectory;
        string patch = Directory.CreateDirectory(Path.Combine(root, "Patch")).FullName;
        void Install(string kind) =>
            File.Copy(Path.Combine(root, kind + ".dll"), Path.Combine(patch, "Orbit.Game.dll"), overwrite: true);

        foreach (string kind in new[] { "PROPERTY", "FUNCTION" })
        {
            Install(kind);
            try { session.Reload(2); throw new InvalidDataException($"Incompatible {kind} patch passed."); }
            catch (InvalidDataException ex) when (ex.Message.StartsWith("Blueprint member")) { }
            if (AppContext.GetData("Probe.Created") is not 1 || session.Scripts != old || world.IsReloading)
                throw new InvalidDataException("Incompatible game entered validation or displaced the old DLL.");
        }
        Install("COMPATIBLE");
        AppContext.SetData("Probe.Reject", true);
        try { session.Reload(2); throw new InvalidDataException("Reload should have failed."); }
        catch (ApplicationException ex) when (ex.Message == "candidate rejected") { }
        if (AppContext.GetData("Probe.Canceled") is not true || AppContext.GetData("Probe.Revoked") is not true ||
            AppContext.GetData("Probe.Starts") is not 1 || AppContext.GetData("Probe.Stops") != null ||
            AppContext.GetData("Probe.Activated") != null || _spawned != 0 || session.Scripts != old ||
            world.IsReloading || world.ActorScripts != old.Actors || world.ObjectScope != old.Objects ||
            !old.Objects.Writable || lifetime.IsCancellationRequested || pending.IsCompleted)
            throw new InvalidDataException("Rejection leaked candidate effects or invalidated the live controller.");
        var rejected = (ExecutionContext)AppContext.GetData("Probe.Context")!;
        AppContext.SetData("Probe.Context", null);
        ExecutionContext.Run(rejected, _ =>
        {
            try { world.SpawnTargetPoint(default); throw new InvalidDataException("An expired callback mutated the world."); }
            catch (InvalidOperationException ex) when (ex.Message.Contains("retirement")) { }
        }, null);
        world.PumpGameTime();
        if (!pending.IsCompletedSuccessfully) throw new InvalidDataException("The old schedule did not resume.");
        pending.GetAwaiter().GetResult();
        AppContext.SetData("Probe.Reject", false);
        var errors = Console.Error;
        var diagnostic = new StringWriter();
        Console.SetError(diagnostic);
        try { session.Reload(2); }
        finally { Console.SetError(errors); }
        if (!diagnostic.ToString().Contains("expected post-commit error"))
            throw new InvalidDataException("The post-commit exception was not reported.");
        if (session._module.Game.Version != 2 || world.IsReloading || session.Scripts == old || !lifetime.IsCancellationRequested ||
            AppContext.GetData("Probe.Activated") is not true || AppContext.GetData("Probe.Committed") is not true ||
            AppContext.GetData("Probe.Starts") is not 2 || AppContext.GetData("Probe.Stops") is not 1 ||
            _spawned != 1 || world.ActorScripts != session.Scripts!.Actors || !session.Scripts.Objects.Writable)
            throw new InvalidDataException("Post-commit exception corrupted the replacement.");
        session.Stop(0);
        if (AppContext.GetData("Probe.Stops") is not 2) throw new InvalidDataException("Subsystem teardown was lost.");
        Console.WriteLine("PASS  Blueprint member compatibility, candidate rollback, cancellation and activation isolation.");
    }

    internal static WorldSession TestSession(ActorScripts scripts)
    {
        var session = (WorldSession)RuntimeHelpers.GetUninitializedObject(typeof(WorldSession));
        session.Scripts = scripts;
        return session;
    }
}

public static partial class Entry
{
    internal static unsafe void VerifyScriptFailures(ActorScripts scripts, ulong owner)
    {
        const uint id = 2, mount = 1;
        delegate* unmanaged[Cdecl]<uint, ulong, uint, int, char*, int, float, int, nint, int> callback = &DispatchScript;
        int Invoke(int op, int value) => callback(mount, owner, id, op, null, 0, 0, value, 0);
        string Read(int op)
        {
            char* buffer = stackalloc char[512];
            int size = callback(mount, owner, id, ReadFailure, null, 512, 0, op, (nint)buffer);
            if (size < 0 || size >= 512 || (size > 0 && buffer[size] != '\0'))
                throw new InvalidDataException("Invalid callback diagnostic.");
            return new string(buffer, 0, size);
        }

        _sessions = new() { [mount] = WorldSession.TestSession(scripts) };
        var stderr = Console.Error;
        using var captured = new StringWriter();
        try
        {
            Console.SetError(captured);
            foreach (int reply in new[] { int.MinValue, -3, -2, -1, 0, 1, int.MaxValue })
                if (Invoke(4, reply) != reply || Read(4) != "")
                    throw new InvalidDataException("A scalar reply became an error.");
            if (Invoke(5, 0) != -2 || !Read(5).Contains("ApplicationException: test callback") || Read(5) != "")
                throw new InvalidDataException("Exception did not produce a one-shot diagnostic.");
            if (Invoke(5, 0) != -2 || Invoke(4, -2) != -2 || Read(5) != "")
                throw new InvalidDataException("A stale diagnostic escaped from an earlier callback.");
            if (Invoke(6, 0) != -2 || !Read(6).Contains("MissingMethodException"))
                throw new InvalidDataException("Unknown function slot produced a scalar result.");
        }
        finally
        {
            Console.SetError(stderr);
            _sessions = null;
        }
        Console.WriteLine("PASS  int32 callback results, exception diagnostics, stale failure isolation and missing slots.");
    }
}
