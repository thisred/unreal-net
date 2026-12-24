using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Orbit.Bindings;

namespace Orbit.Host;

public static partial class Entry
{
    private static WorldSession? _session;
    private static uint _mount;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static unsafe int Dispatch(int operation, uint mount, int slot, ulong schema, nint* functions,
        int count, char* error, int capacity)
    {
        try
        {
#if ORBIT_STANDALONE
            if (operation == -1)
#else
            // UIKit starts a stand-alone panel (0). UE starts a world (-1) with optional panels.
            if (operation is 0 or -1)
#endif
            {
                WidgetHandle.Connect(mount, schema, functions, count);
                _mount = mount;
                try
                {
                    _session = new WorldSession();
                    if (WidgetHandle.World is { } world)
                    {
                        delegate* unmanaged[Cdecl]<uint, ulong, uint, int, char*, int, float, int, nint, int> callback = &DispatchScript;
                        var install = (delegate* unmanaged[Cdecl]<uint, nint, int>)world.Function(ActorWorld.SetScriptSinkSlot);
                        if (install(mount, (nint)callback) != 0)
                        {
                            throw new InvalidOperationException("UE rejected the script callback.");
                        }
                    }
                    _session.Start();
                    AfterStart(_session, operation, mount);
                }
                catch
                {
                    Disconnect();
                    throw;
                }
            }
            else if (mount != _mount || _session == null)
            {
                return -2;
            }
            else if (operation == 1)
            {
                Disconnect(slot);
            }
            else
            {
                switch (operation)
                {
                    case -4:
                        _session.Reload(slot);
                        break;
                    case -5:
                        _session.Tick(collected: slot != 0);
                        break;
                    case -6:
                        WidgetHandle.World?.CancelPendingWork();
                        break;
#if ORBIT_EDITOR
                    case -7:
                        return _session.UpdateMethods(slot);
#endif
                    default:
                        bool handled = false;
                        DispatchExtension(_session, operation, slot, ref handled);
                        if (!handled)
                        {
                            return -2;
                        }
                        break;
                }
                AfterDispatch(_session);
            }

            return 0;
        }
        catch (Exception ex)
        {
            if (error != null && capacity > 0)
            {
                int length = Math.Min(capacity - 1, ex.Message.Length);
                ex.Message.AsSpan(0, length).CopyTo(new Span<char>(error, length));
                error[length] = '\0';
            }
#if ORBIT_EDITOR
            // The editor may stage a compatible DLL only after this explicit refusal.
            if (operation == -7 && ex is MethodBuildRequiredException) return 3;
#endif
            return -1;
        }
    }

    static partial void AfterStart(WorldSession session, int operation, uint mount);
    static partial void DispatchExtension(WorldSession session, int operation, int slot, ref bool handled);
    static partial void AfterDispatch(WorldSession session);

    private static void Disconnect(int remaining = 0)
    {
        try
        {
            _session?.Stop(remaining);
        }
        finally
        {
            _session = null;
            _mount = 0;
            WidgetHandle.Disconnect();
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int DispatchScript(uint mount, ulong owner, uint id, int operation, char* text,
        int length, float deltaSeconds, int value, nint frame)
    {
        try
        {
            if (mount != _mount || owner >> 32 != mount || _session?.Scripts is not { } scripts ||
                length < 0 || length > 1024 || (length > 0 && text == null))
            {
                return -1;
            }
            return scripts.Dispatch(owner, id, operation, new ReadOnlySpan<char>(text, length), deltaSeconds, value, frame);
        }
        catch (Exception ex)
        {
            // An exception must never cross the unmanaged callback boundary.
            try
            {
                _session?.Scripts?.ReportFailure(owner, id, operation, ex);
            }
            catch
            {
                return -3;
            }
            return -2;
        }
    }
}
