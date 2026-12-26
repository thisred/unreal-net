using System.Runtime.CompilerServices;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;

namespace Orbit.Bindings;

/// <summary>A component overlap transition. The other actor or component can expire before delivery.</summary>
public readonly record struct ComponentOverlap(UPrimitiveComponent Component, AActor? OtherActor,
    UPrimitiveComponent? OtherComponent, int OtherBodyIndex, bool IsBegin, bool FromSweep);

public partial class UPrimitiveComponent
{
    /// <summary>Receive future UE begin/end events in order at world tick end. Dispose on the game thread.
    /// Both components must generate overlap events. Subscriptions end with the script or game DLL.</summary>
    public IDisposable SubscribeOverlap(Action<ComponentOverlap> callback)
    {
        ArgumentNullException.ThrowIfNull(callback);
        return _world.SubscribeOverlap(this, callback);
    }
}

public sealed unsafe partial class ActorWorld
{
    // During reload both versions can observe the same UE component. Keep one native binding until
    // the last listener retires, whether the candidate commits or rolls back.
    private readonly Dictionary<ulong, List<OverlapListener>> _overlaps = [];
    private int _overlapSweep;

    private sealed class OverlapListener(ActorWorld world, UPrimitiveComponent source, Invocation owner,
        Action<ComponentOverlap> callback) : IDisposable
    {
        internal readonly UPrimitiveComponent Source = source;
        internal readonly Invocation Owner = owner;
        internal Action<ComponentOverlap>? Callback = callback;

        public void Dispose()
        {
            if (Callback == null) return;
            world.RemoveOverlap(this);
        }
    }

    private readonly record struct OverlapDelivery(OverlapListener Listener, ulong Actor, ulong Component,
        int BodyIndex, byte Flags);

    internal IDisposable SubscribeOverlap(UPrimitiveComponent source, Action<ComponentOverlap> callback)
    {
        ObjectDisposedException.ThrowIf(!source.IsValid(), source);
        var owner = CurrentInvocation();
        if (owner.Canceled(default) is { } canceled) throw new OperationCanceledException(canceled);
        var key = source.NativeKey;
        if (!_overlaps.TryGetValue(key, out var listeners))
        {
            var install = (delegate* unmanaged[Cdecl]<ulong, nint, int>)Function(SetOverlapSinkSlot);
            delegate* unmanaged[Cdecl]<ulong, ulong, ulong, int, byte, int> sink = &QueueOverlap;
            AActor.Check(install(key, (nint)sink));
            _overlaps.Add(key, listeners = []);
        }
        var listener = new OverlapListener(this, source, owner, callback);
        listeners.Add(listener);
        return listener;
    }

    private void RemoveOverlap(OverlapListener listener)
    {
        var uninstall = (delegate* unmanaged[Cdecl]<ulong, nint, int>)Function(SetOverlapSinkSlot, recoverySafe: true);
        var key = listener.Source.NativeKey;
        listener.Callback = null;
        var listeners = _overlaps[key];
        listeners.Remove(listener);
        if (listeners.Count != 0) return;
        _overlaps.Remove(key);
        // No binding remains to remove if UE already destroyed the source.
        int result = uninstall(key, 0);
        if (result != -1) AActor.Check(result);
    }

    // The delegate can fire inside a move, a physics update, or a script callback. Capture only the
    // listeners present at that instant. Never run game code or unwind an exception into Unreal here.
    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int QueueOverlap(ulong key, ulong actor, ulong component, int bodyIndex, byte flags)
    {
        try
        {
            var world = WidgetHandle.FindWorld((uint)(key >> 32));
            if (world == null || key >> 32 != world._mount || Environment.CurrentManagedThreadId != world._thread)
                return -1;
            if (world._overlaps.TryGetValue(key, out var listeners))
            {
                foreach (var listener in listeners)
                    listener.Owner.Schedule.Overlaps.Enqueue(new(listener, actor, component, bodyIndex, flags));
            }
            return 0;
        }
        catch
        {
            return -1;
        }
    }

    private void PruneOverlaps()
    {
        foreach (var (key, listeners) in _overlaps)
        {
            bool valid = IsComponentValid(key);
            for (int i = listeners.Count - 1; i >= 0; --i)
                if (!valid || listeners[i].Owner.Canceled(default) != null)
                    RemoveOverlap(listeners[i]);
        }
    }

    internal ExceptionDispatchInfo? PumpOverlaps()
    {
        // Amortize cleanup for sources destroyed by UE, without polling overlap sets every frame.
        if (_overlaps.Count != 0 && ++_overlapSweep % 64 == 0) PruneOverlaps();
        var pending = _schedule.Overlaps;
        ExceptionDispatchInfo? failure = null;
        for (int count = pending.Count; count > 0; --count)
        {
            var item = pending.Dequeue();
            var listener = item.Listener;
            if (listener.Callback is not { } callback) continue;
            if (listener.Owner.Canceled(default) != null || !listener.Source.IsValid())
            {
                RemoveOverlap(listener);
                continue;
            }
            var previous = _invocation.Value;
            try
            {
                _invocation.Value = listener.Owner;
                var actor = item.Actor == 0 ? null : FindActor(new ActorId(item.Actor));
                var component = IsComponentValid(item.Component) ? GetComponentProxy<UPrimitiveComponent>(item.Component) : null;
                callback(new(listener.Source, actor, component, item.BodyIndex,
                    (item.Flags & 1) != 0, (item.Flags & 2) != 0));
            }
            catch (Exception ex)
            {
                // Let other listeners and this frame's awaiters run before reporting to the host.
                failure ??= ExceptionDispatchInfo.Capture(ex);
            }
            finally
            {
                _invocation.Value = previous;
            }
        }
        return failure;
    }
}
