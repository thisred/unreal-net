using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Orbit.Bindings;

namespace Orbit.Host;

public static class Entry
{
    private static PanelSession? _session;
    private static uint _mount;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static unsafe int Dispatch(int operation, uint mount, int slot, ulong schema, nint* functions,
        int count, char* error, int capacity)
    {
        try
        {
            if (operation == 0)
            {
                WidgetHandle.Connect(mount, schema, functions, count);
                _mount = mount;
                _session = new PanelSession(mount, Environment.GetEnvironmentVariable("ORBIT_PROBE"));
                if (WidgetHandle.World is { } world)
                {
                    delegate* unmanaged[Cdecl]<uint, ulong, uint, int, char*, int, float, int, int> callback = &DispatchScript;
                    var install = (delegate* unmanaged[Cdecl]<uint, nint, int>)world.Function(ActorWorld.SetScriptSinkSlot);
                    if (install(mount, (nint)callback) != 0)
                    {
                        throw new InvalidOperationException("UE rejected the script callback.");
                    }
                }
                _session.Start();
            }
            else if (operation == 1)
            {
                try
                {
                    _session?.Dispose();
                }
                finally
                {
                    _session = null;
                    _mount = 0;
                    WidgetHandle.Disconnect();
                }
            }
            else if (mount == _mount && _session != null)
            {
                _session.Dispatch(slot, operation - 2);
                _session.VerifyUnloads();
            }
            else
            {
                return -2;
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

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int DispatchScript(uint mount, ulong owner, uint id, int operation, char* text,
        int length, float deltaSeconds, int value)
    {
        try
        {
            if (mount != _mount || owner >> 32 != mount || _session?.Scripts is not { } scripts ||
                length < 0 || length > 1024 || (length > 0 && text == null))
            {
                return -1;
            }
            return scripts.Dispatch(owner, id, operation, new ReadOnlySpan<char>(text, length), deltaSeconds, value);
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
