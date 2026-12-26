using System.Threading.Tasks.Sources;

namespace Orbit.Bindings;

public sealed partial class ActorWorld
{
    private readonly AsyncLocal<Invocation?> _invocation = new();
    private Schedule _schedule = new();
    private Schedule? _previousSchedule;
    internal bool IsReloading => _previousSchedule != null;

    internal void BeginReload()
    {
        if (_previousSchedule != null || _schedule.Closed)
        {
            throw new InvalidOperationException("A world module is already retiring.");
        }
        _previousSchedule = _schedule;
        _schedule = new Schedule();
    }

    internal void EndReload(bool commit)
    {
        var previous = _previousSchedule ?? throw new InvalidOperationException("No module is loading.");
        var candidate = _schedule;
        _schedule = commit ? candidate : previous;
        // Cancellation invokes user continuations synchronously. They must not
        // mutate the winning world through an otherwise valid native handle.
        try { (commit ? previous : candidate).Close(this); }
        finally { _previousSchedule = null; }
    }

    internal void CancelPendingWork()
    {
        _schedule.Close(this);
        _previousSchedule?.Close(this);
        _previousSchedule = null;
    }

    public ulong FrameNumber
    {
        get { return ReadClock().Frame; }
    }

    public double GameTimeSeconds
    {
        get { return ReadClock().Time; }
    }

    private unsafe (ulong Frame, double Time) ReadClock()
    {
        var read = (delegate* unmanaged[Cdecl]<uint, ulong*, double*, int>)Function(ReadWorldClockSlot);
        ulong frame;
        double time;
        AActor.Check(read(_mount, &frame, &time));
        return (frame, time);
    }

    /// <summary>Resume at the end of a later engine frame on the game thread.</summary>
    public ValueTask NextFrameAsync(CancellationToken cancellationToken = default)
    {
        return DelayAsync(0, cancellationToken);
    }

    /// <summary>Wait for game time, including pause and time dilation. Zero waits for the next frame.</summary>
    public ValueTask DelayAsync(double seconds, CancellationToken cancellationToken = default)
    {
        if (!double.IsFinite(seconds) || seconds < 0)
        {
            throw new ArgumentOutOfRangeException(nameof(seconds));
        }
        var (frame, time) = ReadClock();
        var owner = CurrentInvocation();
        if (owner.Canceled(cancellationToken) is { } canceled)
        {
            return ValueTask.FromCanceled(canceled);
        }
        var wait = new GameWait(owner, cancellationToken, frame, time + seconds);
        owner.Schedule.Waits.Enqueue(wait);
        return wait.Task;
    }

    /// <summary>Directly await from work started in a game callback. Already on the game thread completes inline.</summary>
    public ValueTask SwitchToGameThreadAsync(CancellationToken cancellationToken = default)
    {
        var owner = CurrentInvocation();
        if (owner.Canceled(cancellationToken) is { } canceled)
        {
            return ValueTask.FromCanceled(canceled);
        }
        if (Environment.CurrentManagedThreadId == _thread)
        {
            return ValueTask.CompletedTask;
        }
        return new GameWait(owner, cancellationToken, null, 0).Task;
    }

    private Invocation CurrentInvocation()
    {
        if (_invocation.Value is { } current)
        {
            return current;
        }
        if (Environment.CurrentManagedThreadId != _thread)
        {
            throw new InvalidOperationException("Start worker tasks in a game callback and preserve ExecutionContext.");
        }
        return _schedule.Root;
    }

    internal CallbackScope EnterCallback(ActorBehavior? script = null)
    {
        return new CallbackScope(this, script);
    }

    // Reuse the immutable context of a top-level Tick. Writing AsyncLocal every frame
    // allocates even if the same Invocation is reused. ExecutionContext.Run also lets
    // work started by Tick capture the correct lifetime when it leaves the game thread.
    internal sealed class TickContext
    {
        private readonly ActorBehavior _script;
        private readonly ExecutionContext _parent;
        private readonly ExecutionContext _context;
        private readonly Schedule _schedule;
        private float _delta;

        internal TickContext(ActorWorld world, ActorBehavior script, ExecutionContext parent)
        {
            _script = script;
            _parent = parent;
            _schedule = world._schedule;
            using var scope = world.EnterCallback(script);
            _context = ExecutionContext.Capture()!;
        }

        internal bool Matches(ActorWorld world, ExecutionContext parent) =>
            ReferenceEquals(_parent, parent) && ReferenceEquals(_schedule, world._schedule);

        internal void Run(float delta)
        {
            _delta = delta;
            ExecutionContext.Run(_context, static state =>
            {
                var tick = (TickContext)state!;
                tick._script.Tick(tick._delta);
            }, this);
        }
    }

    internal void DispatchTick(ActorBehavior script, float delta)
    {
        // Never retain a nested callback's caller, or override suppressed context flow.
        if (_invocation.Value != null || ExecutionContext.Capture() is not { } parent)
        {
            using var scope = EnterCallback(script);
            script.Tick(delta);
            return;
        }
        var tick = script.TickScope;
        if (tick == null || !tick.Matches(this, parent))
            script.TickScope = tick = new TickContext(this, script, parent);
        tick.Run(delta);
    }

    internal readonly struct CallbackScope : IDisposable
    {
        private readonly ActorWorld _world;
        private readonly Invocation? _previous;

        internal CallbackScope(ActorWorld world, ActorBehavior? script = null)
        {
            _world = world;
            _previous = world._invocation.Value;
            // A Blueprint override can synchronously call back into the same script during its UE event.
            if (script != null && _previous?.Schedule == world._schedule && _previous.Lifetime == script.LifetimeToken)
            {
                return;
            }
            world._invocation.Value = script == null ? world._schedule.Root :
                new Invocation(world._schedule, script.LifetimeToken);
        }

        public void Dispose()
        {
            _world._invocation.Value = _previous;
        }
    }

    private sealed record Invocation(Schedule Schedule, CancellationToken Lifetime)
    {
        internal CancellationToken? Canceled(CancellationToken token)
        {
            if (token.IsCancellationRequested) return token;
            if (Lifetime.IsCancellationRequested) return Lifetime;
            if (Schedule.Closed) return new CancellationToken(true);
            return null;
        }
    }

    private sealed class Schedule
    {
        internal readonly Invocation Root;
        internal readonly List<AssetRequest> Assets = [];
        internal readonly List<RetainedAsset> Retained = [];
        internal readonly Queue<OverlapDelivery> Overlaps = new();
        internal readonly Queue<InputDelivery> Inputs = new();
        internal readonly Queue<GameWait> Waits = new();
        private readonly Queue<GameWait> _workers = new();
        private CancellationTokenSource? _downloads;
        internal CancellationToken DownloadToken => (_downloads ??= new()).Token;
        internal volatile bool Closed;

        internal Schedule()
        {
            Root = new Invocation(this, default);
        }

        internal bool Post(GameWait wait)
        {
            lock (_workers)
            {
                if (Closed) return false;
                _workers.Enqueue(wait);
                return true;
            }
        }

        internal void CollectWorkers(bool closing)
        {
            lock (_workers)
            {
                if (closing) Closed = true;
                while (_workers.TryDequeue(out var wait))
                {
                    Waits.Enqueue(wait);
                }
            }
        }

        internal void Close(ActorWorld world)
        {
            // A failed native release or a throwing cancellation handler must
            // not strand the rest of the retiring module's continuations.
            List<Exception>? errors = null;
            void Drain(Action cleanup)
            {
                try { cleanup(); }
                catch (Exception ex) { (errors ??= []).Add(ex); }
            }
            CollectWorkers(closing: true);
            if (_downloads != null) Drain(_downloads.Cancel);
            Drain(() => world.CloseInputs(this));
            Overlaps.Clear();
            Drain(world.PruneOverlaps);
            while (Waits.TryDequeue(out var wait))
            {
                try { wait.TryComplete(0, 0); }
                catch (Exception ex) { (errors ??= []).Add(ex); }
            }
            Drain(() => world.CancelAssetLoads(Assets));
            foreach (var record in Retained.ToArray()) Drain(record.Lease.Dispose);
            if (errors != null) throw new AggregateException(errors);
        }
    }

    internal void PumpGameTime()
    {
        var schedule = _schedule;
        schedule.CollectWorkers(closing: false);
        var waits = schedule.Waits;
        if (waits.Count == 0) return;
        var (frame, time) = ReadClock();
        // Continuations may schedule another wait or destroy another actor.
        for (int count = waits.Count; count > 0; count--)
        {
            var wait = waits.Dequeue();
            if (!wait.TryComplete(frame, time))
            {
                waits.Enqueue(wait);
            }
        }
    }

    // The generated call holds this lease until UE accepts the frame. A failing argument
    // conversion or invocation releases the callback before any wait is put on the schedule.
    internal sealed class LatentLease : IDisposable
    {
        private readonly ActorWorld _world;
        private readonly Invocation _owner;
        private readonly CancellationToken _token;
        private ulong _key;
        internal UObject Target { get; }

        internal LatentLease(ActorWorld world, CancellationToken token)
        {
            _world = world;
            _owner = world.CurrentInvocation();
            _token = token;
            if (_owner.Canceled(token) is { } canceled) throw new OperationCanceledException(canceled);
            _key = world.CreateLatent();
            try
            {
                Target = world.GetObjectProxy<UObject>(_key) ?? throw new InvalidOperationException("Missing latent target.");
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        internal ValueTask Commit()
        {
            if (_owner.Canceled(_token) is { } canceled) return ValueTask.FromCanceled(canceled);
            var wait = new GameWait(_owner, _token, 0, 0, _world, _key);
            _owner.Schedule.Waits.Enqueue(wait);
            _key = 0;
            return wait.Task;
        }

        public void Dispose()
        {
            if (_key == 0) return;
            _world.LatentCommand(2, _key);
            _key = 0;
        }
    }

    private unsafe ulong CreateLatent()
    {
        var call = (delegate* unmanaged[Cdecl]<uint, int, ulong*, int>)Function(LatentActionSlot);
        ulong key = 0;
        AActor.Check(call(_mount, 0, &key));
        return key;
    }

    private unsafe int LatentCommand(int op, ulong key)
    {
        var call = (delegate* unmanaged[Cdecl]<uint, int, ulong*, int>)Function(LatentActionSlot, recoverySafe: op == 2);
        return call(_mount, op, &key);
    }

    private sealed class GameWait(Invocation owner, CancellationToken token, ulong? origin, double due,
        ActorWorld? latentWorld = null, ulong callback = 0) : IValueTaskSource
    {
        private ManualResetValueTaskSourceCore<bool> _source;

        internal ValueTask Task
        {
            get { return new ValueTask(this, _source.Version); }
        }

        internal bool TryComplete(ulong frame, double time)
        {
            if (owner.Canceled(token) is { } canceled)
            {
                latentWorld?.LatentCommand(2, callback);
                _source.SetException(new OperationCanceledException(canceled));
            }
            else if (latentWorld != null)
            {
                int status = latentWorld.LatentCommand(1, callback);
                if (status == 1) return false;
                latentWorld.LatentCommand(2, callback);
                if (status == 0) _source.SetResult(true);
                else _source.SetException(new InvalidOperationException("The UE latent action ended without invoking its callback."));
            }
            else if (origin.HasValue && (frame <= origin.Value || time < due))
            {
                return false;
            }
            else
            {
                _source.SetResult(true);
            }
            return true;
        }

        public void GetResult(short version)
        {
            _source.GetResult(version);
        }

        public ValueTaskSourceStatus GetStatus(short version)
        {
            return _source.GetStatus(version);
        }

        public void OnCompleted(Action<object?> continuation, object? state, short version, ValueTaskSourceOnCompletedFlags flags)
        {
            _source.OnCompleted(continuation, state, version, flags & ~ValueTaskSourceOnCompletedFlags.UseSchedulingContext);
            // A worker must publish only after registration. Earlier completion could resume await on the worker.
            if (!origin.HasValue && !owner.Schedule.Post(this))
            {
                _source.SetException(new OperationCanceledException(new CancellationToken(true)));
            }
        }
    }
}
