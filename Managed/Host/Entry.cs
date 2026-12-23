using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Orbit.Bindings;

namespace Orbit.Host;

public static class Entry
{
    private static WorldSession? _session;
    private static uint _mount;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static unsafe int Dispatch(int operation, uint mount, int slot, ulong schema, nint* functions,
        int count, char* error, int capacity)
    {
        try
        {
            // UIKit starts a stand-alone panel (0). UE starts a world (-1) with optional panels.
            if (operation is 0 or -1)
            {
                WidgetHandle.Connect(mount, schema, functions, count);
                _mount = mount;
                try
                {
                    string? probe = Environment.GetEnvironmentVariable("ORBIT_PROBE");
                    _session = new WorldSession(probe, probe ?? Environment.GetEnvironmentVariable("ORBIT_MONSTER_PROBE"));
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
                    if (operation == 0)
                    {
                        _session.AttachPanel(mount);
                    }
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
                    case -2:
                        _session.AttachPanel(unchecked((uint)slot));
                        break;
                    case -3:
                        _session.DetachPanel(unchecked((uint)slot));
                        break;
                    case -4:
                        _session.Reload(slot);
                        break;
                    case -5:
                        _session.PumpAssetLoads();
                        break;
                    case -6:
                        WidgetHandle.World?.CancelAssetLoads();
                        break;
                    case >= 2:
                        _session.Dispatch(slot, operation - 2);
                        break;
                    default:
                        return -2;
                }
                _session.VerifyUnloads();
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
            return -1;
        }
    }

    private static void Disconnect(int remaining = 0)
    {
        try
        {
            try
            {
                _session?.Stopped(remaining);
            }
            finally
            {
                _session?.Dispose();
            }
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
