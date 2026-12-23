using System.Diagnostics;
using System.Globalization;
using Orbit.Bindings;

namespace Orbit.Host;

internal sealed partial class WorldSession
{
    private string? _patchDirectory;
    private long _nextPoll;
    private bool _verifyUnload;
    private WeakReference? _retired;
    private string? _pendingResult;
    private int _collections;

    private static readonly string SessionId = Environment.ProcessId.ToString(CultureInfo.InvariantCulture);

    partial void Started()
    {
        if (!OperatingSystem.IsWindows() || Environment.GetEnvironmentVariable("UNREALNET_HOTFIX") != "1")
        {
            return;
        }

        try
        {
            string root = Path.GetDirectoryName(typeof(GameModule).Assembly.Location)!;
            string directory = Directory.CreateDirectory(Path.Combine(root, "Patch")).FullName;
            Publish(Path.Combine(directory, "session.txt"), SessionId);
            _verifyUnload = Environment.GetEnvironmentVariable("UNREALNET_VERIFY_UNLOAD") == "1";
            _patchDirectory = directory;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            Console.Error.WriteLine($"Unable to publish the development session: {ex.Message}");
        }
    }

    partial void AfterTick(ActorWorld world)
    {
        if (_patchDirectory == null)
        {
            return;
        }
        long now = Stopwatch.GetTimestamp();
        if (now < _nextPoll)
        {
            return;
        }
        _nextPoll = now + Stopwatch.Frequency / 10;
        try
        {
            if (_pendingResult != null)
            {
                CheckUnload();
                return;
            }

            string request = Path.Combine(_patchDirectory, "request.txt");
            if (!File.Exists(request) || !OwnsSession(_patchDirectory))
            {
                return;
            }
            string[] parts = File.ReadAllText(request).Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length != 3 || parts[0] != SessionId || !Guid.TryParseExact(parts[1], "N", out _))
            {
                return;
            }
            string result = Path.Combine(_patchDirectory, parts[1] + ".result");
            File.Delete(request);
            if (File.Exists(result))
            {
                return;
            }
            if (parts[2] is not ("1" or "2"))
            {
                Publish(result, "error Expected version 1 or 2.");
                return;
            }

            int version = parts[2] == "1" ? 1 : 2;
            try
            {
                Reload(version);
            }
            catch (Exception ex)
            {
                Publish(result, "error " + ex.GetBaseException().Message.ReplaceLineEndings(" "));
                return;
            }

            if (_verifyUnload)
            {
                _collections = 0;
                _pendingResult = result;
            }
            else
            {
                Publish(result, $"ok {SessionId} {version}");
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            Console.Error.WriteLine($"Unable to process the development request: {ex.Message}");
        }
    }

    partial void Committed(GameModule previous)
    {
        if (_verifyUnload)
        {
            _retired = new WeakReference(previous, trackResurrection: true);
        }
    }

    private void CheckUnload()
    {
        // Only the opt-in verification run collects. Give finalizers time between ticks.
        if (_retired is { IsAlive: true } && _collections++ < 8)
        {
            GC.Collect();
            return;
        }
        string status = _retired is { IsAlive: false } ? "unloaded" : "retained";
        Publish(_pendingResult!, $"ok {SessionId} {_module.Game.Version}\n{status}");
        _pendingResult = null;
        _retired = null;
    }

    partial void Stopping(int remaining)
    {
        if (_patchDirectory == null)
        {
            return;
        }
        try
        {
            if (OwnsSession(_patchDirectory))
            {
                File.Delete(Path.Combine(_patchDirectory, "session.txt"));
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            Console.Error.WriteLine($"Unable to close the development session: {ex.Message}");
        }
        _patchDirectory = null;
    }

    private static bool OwnsSession(string directory)
    {
        return File.ReadAllText(Path.Combine(directory, "session.txt")) == SessionId;
    }

    private static void Publish(string path, string message)
    {
        string temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            File.WriteAllText(temp, message);
            File.Move(temp, path, overwrite: true);
        }
        finally
        {
            File.Delete(temp);
        }
    }
}
