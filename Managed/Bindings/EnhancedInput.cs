using System.Diagnostics.CodeAnalysis;
using System.Runtime.CompilerServices;
using System.Runtime.ExceptionServices;
using System.Runtime.InteropServices;

namespace Orbit.Bindings;

/// <summary>Bind one Enhanced Input trigger event at a time. Started and Triggered may occur in the same frame.</summary>
public enum ETriggerEvent : byte
{
    Triggered = 1, Started = 2, Ongoing = 4, Canceled = 8, Completed = 16
}

public enum EInputActionValueType : byte { Boolean, Axis1D, Axis2D, Axis3D }

/// <summary>Snapshot of UE's processed value. Digital and one-dimensional actions use X.</summary>
public readonly record struct FInputActionValue(EInputActionValueType Type, double X, double Y, double Z)
{
    public bool IsPressed => X != 0 || Y != 0 || Z != 0;
    public FVector Vector => new(X, Y, Z);
}

public sealed unsafe partial class ActorWorld
{
    private readonly Dictionary<ulong, InputBinding> _inputs = [];
    private ulong _lastInput;

    /// <summary>Apply a cooked /Game/.../IMC.IMC context for the local player. Scopes with the same priority
    /// share a mapping. Disposing the last scope never removes a mapping preinstalled by the game.</summary>
    public IDisposable AddInputMappingContext(string path, int priority = 0, int playerIndex = 0)
    {
        var add = (delegate* unmanaged[Cdecl]<uint, int, char*, int, int, ulong, int>)Function(AddInputMappingSlot);
        var owner = InputOwner(path, playerIndex);
        ulong token = checked(++_lastInput);
        fixed (char* text = path)
        {
            int result = add(_mount, playerIndex, text, path.Length, priority, token);
            if (result == -3) throw new InvalidOperationException($"Input mapping '{path}' already has a different priority.");
            CheckInput(result, path, playerIndex);
        }
        return TrackInput(token, owner, null);
    }

    /// <summary>Bind a cooked /Game/.../IA.IA action or the unique short name of an action already bound
    /// on this player's controller or pawn. Events run at world tick end. Dispose on the game thread.</summary>
    public IDisposable BindInputAction(string action, ETriggerEvent trigger, Action<FInputActionValue> callback,
        int playerIndex = 0)
    {
        int status = BindInput(action, trigger, callback, playerIndex, out var handle);
        CheckInput(status, action, playerIndex);
        return handle!;
    }

    /// <summary>Return false while the player is unavailable or the action cannot be found.</summary>
    public bool TryBindInputAction(string action, ETriggerEvent trigger, Action<FInputActionValue> callback,
        [NotNullWhen(true)] out IDisposable? subscription, int playerIndex = 0)
    {
        int status = BindInput(action, trigger, callback, playerIndex, out subscription);
        if (status is 1 or 2) return false;
        CheckInput(status, action, playerIndex);
        return subscription != null;
    }

    private Invocation InputOwner(string name, int playerIndex)
    {
        ArgumentOutOfRangeException.ThrowIfNegative(playerIndex);
        ArgumentException.ThrowIfNullOrWhiteSpace(name);
        if (name.Length > 1023 || name.Contains('\0')) throw new ArgumentException("Invalid input name.", nameof(name));
        var owner = CurrentInvocation();
        if (owner.Canceled(default) is { } canceled) throw new OperationCanceledException(canceled);
        return owner;
    }

    private int BindInput(string action, ETriggerEvent trigger, Action<FInputActionValue> callback, int playerIndex,
        out IDisposable? subscription)
    {
        ArgumentNullException.ThrowIfNull(callback);
        if (!Enum.IsDefined(trigger)) throw new ArgumentOutOfRangeException(nameof(trigger));
        var bind = (delegate* unmanaged[Cdecl]<uint, int, char*, int, byte, ulong, nint, int>)Function(BindInputActionSlot);
        var owner = InputOwner(action, playerIndex);
        ulong token = checked(++_lastInput);
        delegate* unmanaged[Cdecl]<uint, ulong, double, double, double, byte, int> sink = &QueueInput;
        fixed (char* text = action)
        {
            int status = bind(_mount, playerIndex, text, action.Length, (byte)trigger, token, (nint)sink);
            subscription = status == 0 ? TrackInput(token, owner, callback) : null;
            return status;
        }
    }

    private static void CheckInput(int status, string name, int index)
    {
        switch (status)
        {
            case 1: throw new InvalidOperationException($"Local player {index} is not ready. Bind after player setup.");
            case 2: throw new KeyNotFoundException($"Unknown input '{name}'. Check the asset path, cook settings or existing bindings.");
            case -2: throw new ArgumentException($"Invalid input name or asset path '{name}'.");
            case -3: throw new ArgumentException($"Ambiguous input action '{name}'. Specify the full asset path.");
            case -4: throw new NotSupportedException($"Player {index} needs Enhanced Player Input and an Enhanced Input Component.");
            default: AActor.Check(status); break;
        }
    }

    private InputBinding TrackInput(ulong token, Invocation owner, Action<FInputActionValue>? callback)
    {
        var binding = new InputBinding(this, token, owner, callback);
        _inputs.Add(token, binding);
        // Loading assets or adding a context can synchronously trigger an actor's EndPlay.
        if (owner.Canceled(default) is { } canceled)
        {
            binding.Dispose();
            throw new OperationCanceledException(canceled);
        }
        binding.Retirement = owner.Lifetime.UnsafeRegister(static state => ((InputBinding)state!).Dispose(), binding);
        return binding;
    }

    private sealed class InputBinding(ActorWorld world, ulong token, Invocation owner,
        Action<FInputActionValue>? callback) : IDisposable
    {
        internal readonly Invocation Owner = owner;
        internal Action<FInputActionValue>? Callback = callback;
        internal CancellationTokenRegistration Retirement;
        private bool _disposed;

        public void Dispose()
        {
            if (_disposed) return;
            var remove = (delegate* unmanaged[Cdecl]<uint, ulong, int>)world.Function(
                Callback == null ? RemoveInputMappingSlot : UnbindInputActionSlot);
            _disposed = true;
            Callback = null;
            Retirement.Unregister();
            world._inputs.Remove(token);
            AActor.Check(remove(world._mount, token));
        }
    }

    private void CloseInputs(Schedule schedule)
    {
        schedule.Inputs.Clear();
        if (_inputs.Count == 0) return;
        foreach (var binding in _inputs.Values.ToArray())
            if (binding.Owner.Schedule == schedule) binding.Dispose();
    }

    private readonly record struct InputDelivery(InputBinding Binding, FInputActionValue Value);

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static int QueueInput(uint mount, ulong token, double x, double y, double z, byte type)
    {
        try
        {
            var world = WidgetHandle.FindWorld(mount);
            if (world == null || world._mount != mount || Environment.CurrentManagedThreadId != world._thread ||
                type > (byte)EInputActionValueType.Axis3D) return -1;
            if (world._inputs.TryGetValue(token, out var binding) && binding.Callback != null)
                binding.Owner.Schedule.Inputs.Enqueue(new(binding, new((EInputActionValueType)type, x, y, z)));
            return 0;
        }
        catch
        {
            return -1;
        }
    }

    internal ExceptionDispatchInfo? PumpInputActions()
    {
        var pending = _schedule.Inputs;
        ExceptionDispatchInfo? failure = null;
        for (int count = pending.Count; count > 0; --count)
        {
            var item = pending.Dequeue();
            var owner = item.Binding.Owner;
            if (item.Binding.Callback is not { } callback || owner.Canceled(default) != null) continue;
            var previous = _invocation.Value;
            try
            {
                _invocation.Value = owner;
                callback(item.Value);
            }
            catch (Exception ex)
            {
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
