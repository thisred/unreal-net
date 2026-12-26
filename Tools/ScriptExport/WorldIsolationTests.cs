#if !ORBIT_STANDALONE
using Orbit.Bindings;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyWorldIsolation()
    {
        const uint first = 9001, second = 9002;
        int count = OrbitPanel.FunctionCount + ActorWorld.FunctionCount;
        // No function is invoked. Check that selection and dispatch cannot expose another world's table.
        Span<nint> table = stackalloc nint[count];
        table.Fill(1);
        using var session = new WidgetHandle.BindingScope(first);
        WidgetHandle.Connect(first, OrbitPanel.Schema, table);
        ActorWorld server = WidgetHandle.World!;
        try
        {
            using (var nested = new WidgetHandle.BindingScope(second))
            {
                table.Fill(2);
                WidgetHandle.Connect(second, OrbitPanel.Schema, table);
                try
                {
                    if (WidgetHandle.World?.Function(0) != 2 || WidgetHandle.FindWorld(first) != server)
                        throw new InvalidDataException("Lost the original connection.");
                    var access = new ScriptAccess(WidgetHandle.World, 1, 1, [], []);
                    if (access.ResolveActor(0) != null) throw new InvalidDataException("Null Actor changed.");
                    try
                    {
                        access.ResolveActor(((ulong)first << 32) | 0x80000001);
                        throw new InvalidDataException("A foreign Actor pin was silently accepted.");
                    }
                    catch (ArgumentException) { }
                    try
                    {
                        server.Function(0);
                        throw new InvalidDataException("A client accessed the server's native table.");
                    }
                    catch (InvalidOperationException) { }
                    using (var back = new WidgetHandle.BindingScope(first))
                    {
                        if (WidgetHandle.World != server || server.Function(0) != 1)
                            throw new InvalidDataException("Nested dispatch lost the server context.");
                    }
                    if (WidgetHandle.World?.Function(0) != 2)
                        throw new InvalidDataException("Failed to restore the client context.");
                }
                finally { WidgetHandle.Disconnect(second); }
            }
            if (WidgetHandle.FindWorld(second) != null || !server.IsConnected || WidgetHandle.World != server)
                throw new InvalidDataException("Disconnecting a client affected the server.");
        }
        finally { WidgetHandle.Disconnect(first); }
        if (server.IsConnected || WidgetHandle.FindWorld(first) != null)
            throw new InvalidDataException("A retired session retained its world.");
        Console.WriteLine("PASS  nested world callbacks, native handle isolation and independent teardown.");
    }
}
#endif
