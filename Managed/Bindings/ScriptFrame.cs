namespace Orbit.Bindings;

internal sealed unsafe partial class ScriptAccess
{
    private struct FrameSlot
    {
        internal ScriptFrame? Frame;
        internal string?[]? Strings;
        internal bool HasStrings;
    }

    private FrameSlot[]? _frames;

    private nint CreateHandle(string name, out int slot)
    {
        CheckEnabled();
        slot = events[name];
        return AllocateHandle(name);
    }

    private nint AllocateHandle(string name)
    {
        var create = (delegate* unmanaged[Cdecl]<nint>)world.Function(ActorWorld.NewScriptFrameSlot);
        nint handle = create();
        if (handle == 0)
        {
            throw new InvalidOperationException($"UE could not allocate arguments for {name}.");
        }
        return handle;
    }

    internal ScriptFrame CreateFrame(string name)
    {
        nint handle = CreateHandle(name, out int slot);
        return new ScriptFrame(this, handle, slot);
    }

    internal ScriptCall RentCall(string name)
    {
        nint handle = CreateHandle(name, out int slot);
        return StartCall(handle, slot);
    }

    internal ScriptCall RentMember(string name, int operation)
    {
        ObjectDisposedException.ThrowIf(!IsCurrent, this);
        if (operation != 1) CheckEnabled();
        // Non-negative slots denote owned handles. A proxy dispatches by name, never by a script slot.
        return StartCall(AllocateHandle(name), 0);
    }

    internal ScriptCall BorrowCall(nint handle)
    {
        ArgumentOutOfRangeException.ThrowIfZero(handle);
        return StartCall(handle, -1);
    }

    private ScriptCall StartCall(nint handle, int slot)
    {
        // A generated event and its synchronous callback normally occupy the first two entries.
        var frames = _frames ??= new FrameSlot[2];
        int index = 0;
        while (index < frames.Length && frames[index].Frame is { Active: true })
        {
            index++;
        }
        if (index == frames.Length)
        {
            Array.Resize(ref frames, frames.Length * 2);
            _frames = frames;
        }
        var frame = frames[index].Frame;
        if (frame == null || frame.Exhausted)
        {
            frame = frames[index].Frame = new ScriptFrame(this, 0);
        }
        return frame.Start(handle, slot);
    }

    internal string?[]? GetStrings(ScriptFrame? caller, bool create)
    {
        if (_frames == null)
        {
            return null;
        }
        // A callback has a separate UE handle. Its nearest invoking frame owns the strings.
        for (int i = _frames.Length - 1; i >= 0; i--)
        {
            ref var slot = ref _frames[i];
            if (caller == null ? slot.Frame is { IsInvoking: true } : slot.Frame == caller)
            {
                if (create)
                {
                    slot.Strings ??= new string?[17];
                    slot.HasStrings = true;
                }
                return slot.Strings;
            }
        }
        return null;
    }

    internal void ReleaseStrings(ScriptFrame frame)
    {
        foreach (ref var slot in _frames.AsSpan())
        {
            if (slot.Frame == frame)
            {
                if (slot.HasStrings)
                {
                    Array.Clear(slot.Strings!);
                    slot.HasStrings = false;
                }
                return;
            }
        }
    }

    internal void InvokeFrame(int slot, nint handle)
    {
        CheckEnabled();
        var invoke = (delegate* unmanaged[Cdecl]<ulong, uint, int, nint, int>)world.Function(ActorWorld.InvokeScriptFrameSlot);
        AActor.Check(invoke(owner, id, slot, handle));
    }

    internal nint Function(int slot)
    {
        return world.Function(slot);
    }
}

/// <summary>One synchronous generated call. Copies expire together when the call ends.</summary>
public readonly ref struct ScriptCall
{
    private readonly ScriptFrame _frame;
    private readonly uint _generation;

    internal ScriptCall(ScriptFrame frame, uint generation)
    {
        _frame = frame;
        _generation = generation;
    }

    public ScriptValue this[int index]
    {
        get
        {
            _frame.Validate(_generation);
            return _frame[index];
        }
    }

    public void Invoke()
    {
        _frame.Invoke(_generation);
    }

    internal void InvokeMember(BlueprintProxy proxy, int operation, string name, ReadOnlySpan<byte> kinds, string constraints)
        => _frame.Invoke(_generation, proxy, operation, name, kinds, constraints);

    public void Dispose()
    {
        _frame?.Release(_generation);
    }
}

/// <summary>Older generated assemblies receive a dedicated frame that is never recycled.</summary>
public sealed unsafe class ScriptFrame : IDisposable
{
    private readonly ScriptAccess _access;
    private int _event;
    private nint _handle;
    private const int Invoking = -2;
    private uint _generation;

    internal bool Active
    {
        get { return _handle != 0; }
    }

    // Never wrap to the generation of an escaped ScriptValue.
    internal bool Exhausted
    {
        get { return _generation == uint.MaxValue; }
    }

    internal ScriptFrame(ScriptAccess access, nint handle, int eventSlot = -1)
    {
        _access = access;
        _handle = handle;
        _event = eventSlot;
    }

    internal ScriptCall Start(nint handle, int slot)
    {
        _handle = handle;
        _event = slot;
        return new ScriptCall(this, ++_generation);
    }

    internal void Validate(uint generation)
    {
        ObjectDisposedException.ThrowIf(_handle == 0 || generation != _generation, this);
    }

    internal void Release(uint generation)
    {
        if (_handle == 0 || generation != _generation)
        {
            return;
        }
        Dispose();
    }

    public ScriptValue this[int index]
    {
        get
        {
            if ((uint)index > 16)
            {
                throw new ArgumentOutOfRangeException(nameof(index));
            }
            return new ScriptValue(_access, this, index, _generation);
        }
    }

    public void Invoke()
    {
        Invoke(_generation);
    }

    internal void Invoke(uint generation, BlueprintProxy? proxy = null, int operation = 0, string? name = null,
        ReadOnlySpan<byte> kinds = default, string constraints = "")
    {
        Validate(generation);
        int slot = _event;
        if (slot < 0)
        {
            throw new InvalidOperationException("Expected an idle outgoing Blueprint call.");
        }
        _event = Invoking;
        try
        {
            if (proxy == null)
                _access.InvokeFrame(slot, _handle);
            else
                proxy.Dispatch(operation, name!, kinds, _handle, constraints);
        }
        finally
        {
            _event = slot;
        }
    }

    internal bool IsInvoking
    {
        get { return _event == Invoking; }
    }

    internal string?[]? GetStrings(bool create)
    {
        return _access.GetStrings(_event == -1 ? null : this, create);
    }

    internal int Transfer(uint generation, int index, ScriptValueKind kind, void* data, int count, bool write)
    {
        Validate(generation);
        var transfer = (delegate* unmanaged[Cdecl]<nint, int, int, void*, int, byte, int>)
            _access.Function(ActorWorld.TransferScriptArgumentSlot);
        return transfer(_handle, index, (int)kind, data, count, write ? (byte)1 : (byte)0);
    }

    public void Dispose()
    {
        if (_handle == 0)
        {
            return;
        }
        if (_event == Invoking)
        {
            throw new InvalidOperationException("The native call has not returned.");
        }
        if (_event >= 0)
        {
            _access.ReleaseStrings(this);
            var destroy = (delegate* unmanaged[Cdecl]<nint, void>)_access.Function(ActorWorld.DeleteScriptFrameSlot);
            destroy(_handle);
        }
        _handle = 0;
    }
}
