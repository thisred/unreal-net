using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Host;

// Compiled into the temporary SDK host only. No engine or game DLL is needed.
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
    }
}

// Test the actual unmanaged entry point. Constructing WorldSession normally
// would load the game DLL, which this isolated host deliberately does not have.
internal sealed partial class WorldSession
{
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
