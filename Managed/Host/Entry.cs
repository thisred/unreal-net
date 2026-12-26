using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Orbit.Bindings;

namespace Orbit.Host;

public static partial class Entry
{
    [ThreadStatic] private static Dictionary<uint, WorldSession>? _sessions;
    // UE consumes this synchronously before resuming the caller. Never retain an
    // Exception, MethodInfo or delegate here: the gameplay assembly is collectible.
    [ThreadStatic] private static (ulong Owner, uint Script, int Operation, string? Detail) _scriptFailure;
    private const int ReadFailure = -4;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    public static unsafe int Dispatch(int operation, uint mount, int slot, ulong schema, nint* functions,
        int count, char* error, int capacity)
    {
        try
        {
            using var binding = new WidgetHandle.BindingScope(mount);
            var sessions = _sessions ??= [];
#if ORBIT_STANDALONE
            if (operation == -1)
#else
            // UIKit starts a stand-alone panel (0). UE starts a world (-1) with optional panels.
            if (operation is 0 or -1)
#endif
            {
                WidgetHandle.Connect(mount, schema, functions, count);
                try
                {
                    var started = new WorldSession();
                    sessions.Add(mount, started);
                    if (WidgetHandle.World is { } world)
                    {
                        delegate* unmanaged[Cdecl]<uint, ulong, uint, int, char*, int, float, int, nint, int> callback = &DispatchScript;
                        var install = (delegate* unmanaged[Cdecl]<uint, nint, int>)world.Function(ActorWorld.SetScriptSinkSlot);
                        if (install(mount, (nint)callback) != 0)
                        {
                            throw new InvalidOperationException("UE rejected the script callback.");
                        }
                    }
                    started.Start();
                    AfterStart(started, operation, mount);
                }
                catch
                {
                    Disconnect(mount);
                    throw;
                }
            }
            else if (!sessions.TryGetValue(mount, out var session))
            {
                return -2;
            }
            else if (operation == 1)
            {
                Disconnect(mount, slot);
            }
            else
            {
                switch (operation)
                {
                    case -4:
                        session.Reload(slot);
                        break;
                    case -5:
                        session.Tick(collected: slot != 0);
                        break;
                    case -6:
                        WidgetHandle.World?.CancelPendingWork();
                        break;
#if ORBIT_EDITOR
                    case -7:
                        if (sessions.Count != 1)
                            throw new InvalidOperationException("Stop multi-world PIE before applying a method update.");
                        return session.UpdateMethods(slot);
#endif
                    default:
                        bool handled = false;
                        DispatchExtension(session, operation, slot, ref handled);
                        if (!handled)
                        {
                            return -2;
                        }
                        break;
                }
                AfterDispatch(session);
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

    private static void Disconnect(uint mount, int remaining = 0)
    {
        try
        {
            _sessions?.GetValueOrDefault(mount)?.Stop(remaining);
        }
        finally
        {
            _sessions?.Remove(mount);
            WidgetHandle.Disconnect(mount);
        }
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int DispatchScript(uint mount, ulong owner, uint id, int operation, char* text,
        int length, float deltaSeconds, int value, nint frame)
    {
        try
        {
            // The callback ABI is unchanged. For ReadFailure only, frame points to a
            // writable UTF-16 buffer, length is its capacity, value the failed operation.
            if (operation == ReadFailure)
            {
                var failure = _scriptFailure;
                _scriptFailure = default;
                if (failure.Detail == null || owner >> 32 != mount || failure.Owner != owner ||
                    failure.Script != id || failure.Operation != value || frame == 0 || length <= 1)
                    return 0;
                var destination = new Span<char>((void*)frame, length);
                int count = Math.Min(failure.Detail.Length, length - 1);
                failure.Detail.AsSpan(0, count).CopyTo(destination);
                destination[count] = '\0';
                return count;
            }
            _scriptFailure = default;
            if (owner >> 32 != mount || _sessions?.GetValueOrDefault(mount)?.Scripts is not { } scripts ||
                length < 0 || length > 1024 || (length > 0 && text == null))
            {
                _scriptFailure = (owner, id, operation, "Missing world session or invalid callback arguments.");
                return -1;
            }
            using var binding = new WidgetHandle.BindingScope(mount);
            int result = scripts.Dispatch(owner, id, operation, new ReadOnlySpan<char>(text, length), deltaSeconds, value, frame);
            // A nested callback may have failed while the outer method handled it.
            _scriptFailure = default;
            return result;
        }
        catch (Exception ex)
        {
            // An exception must never cross the unmanaged callback boundary.
            try
            {
                string detail = _sessions?.GetValueOrDefault(mount)?.Scripts?.ReportFailure(owner, id, operation, ex)
                    ?? ex.ToString();
                _scriptFailure = (owner, id, operation, detail.Replace('\0', '\uFFFD'));
            }
            catch
            {
                _scriptFailure = (owner, id, operation, "The script threw and its exception could not be formatted.");
                return -3;
            }
            return -2;
        }
    }
}
