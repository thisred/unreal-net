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
}
