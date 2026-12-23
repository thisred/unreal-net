namespace Orbit.Bindings;

internal sealed unsafe partial class ScriptAccess
{
    internal ScriptFrame CreateFrame(string name)
    {
        CheckEnabled();
        int slot = events[name];
        var create = (delegate* unmanaged[Cdecl]<nint>)world.Function(ActorWorld.NewScriptFrameSlot);
        nint handle = create();
        if (handle == 0)
        {
            throw new InvalidOperationException($"UE could not allocate arguments for {name}.");
        }
        return new ScriptFrame(this, handle, slot);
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

/// <summary>Generated call sites own outgoing frames. Incoming frames are borrowed until the callback returns.</summary>
public sealed unsafe class ScriptFrame : IDisposable
{
    private readonly ScriptAccess _access;
    private readonly int _event;
    private nint _handle;
    private bool _invoking;

    internal ScriptFrame(ScriptAccess access, nint handle, int eventSlot = -1)
    {
        _access = access;
        _handle = handle;
        _event = eventSlot;
    }

    public ScriptValue this[int index]
    {
        get
        {
            if ((uint)index > 16)
            {
                throw new ArgumentOutOfRangeException(nameof(index));
            }
            return new ScriptValue(_access, this, index);
        }
    }

    public void Invoke()
    {
        ObjectDisposedException.ThrowIf(_handle == 0, this);
        if (_event < 0 || _invoking)
        {
            throw new InvalidOperationException("Expected an idle outgoing Blueprint call.");
        }
        _invoking = true;
        try
        {
            _access.InvokeFrame(_event, _handle);
        }
        finally
        {
            _invoking = false;
        }
    }

    internal int Transfer(int index, ScriptValueKind kind, void* data, int count, bool write)
    {
        ObjectDisposedException.ThrowIf(_handle == 0, this);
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
        if (_invoking)
        {
            throw new InvalidOperationException("The native call has not returned.");
        }
        if (_event >= 0)
        {
            var destroy = (delegate* unmanaged[Cdecl]<nint, void>)_access.Function(ActorWorld.DeleteScriptFrameSlot);
            destroy(_handle);
        }
        _handle = 0;
    }
}
