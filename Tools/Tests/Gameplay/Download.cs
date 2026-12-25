using System.Net;
using System.Net.Sockets;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using Orbit.Bindings;
using Orbit.Host;

internal static class DownloadTests
{
    private static readonly int GameThread = Environment.CurrentManagedThreadId;
    private static readonly string Saved = Path.Combine(AppContext.BaseDirectory, "Saved");
    private static readonly TimeSpan Timeout = TimeSpan.FromSeconds(10);
    private static int _mounts;
    private static int _travels;

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int SavedPath(uint mount, char* path, int capacity)
    {
        if (Environment.CurrentManagedThreadId != GameThread) return -2;
        Saved.CopyTo(new Span<char>(path, capacity));
        return Saved.Length;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int Mount(uint mount, char* path, int count)
    {
        if (Environment.CurrentManagedThreadId != GameThread || !File.Exists(new string(path, 0, count))) return -2;
        _mounts++;
        return 0;
    }

    [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
    private static unsafe int Open(uint mount, char* map, int count, char* mode, int length)
    {
        if (Environment.CurrentManagedThreadId != GameThread || _mounts <= _travels) return -2;
        _travels++;
        return 0;
    }

    private sealed class Reporter(Action<FeatureDownloadProgress> action) : IProgress<FeatureDownloadProgress>
    {
        public void Report(FeatureDownloadProgress value)
        {
            Check(Environment.CurrentManagedThreadId != GameThread, "Download ran on the game thread.");
            action(value);
        }
    }

    private static void Check(bool test, string message)
    {
        if (!test) throw new Exception(message);
    }

    private static void Expect<T>(Action action) where T : Exception
    {
        try { action(); }
        catch (T) { return; }
        throw new Exception($"Expected {typeof(T).Name}.");
    }

    private static void Wait(Task task) => task.WaitAsync(Timeout).GetAwaiter().GetResult();

    public static unsafe void Main()
    {
        // The range fixture must see each request exactly once, including deliberately truncated responses.
        // An environment proxy can retry those requests before the test client ever sees them.
        Environment.SetEnvironmentVariable("NO_PROXY", IPAddress.Loopback.ToString());
        nint[] table = new nint[ActorWorld.FunctionCount];
        table[ActorWorld.GetSavedDirectorySlot] = (nint)(delegate* unmanaged[Cdecl]<uint, char*, int, int>)&SavedPath;
        table[ActorWorld.MountIoStoreChunkSlot] = (nint)(delegate* unmanaged[Cdecl]<uint, char*, int, int>)&Mount;
        table[ActorWorld.OpenGameLevelSlot] = (nint)(delegate* unmanaged[Cdecl]<uint, char*, int, char*, int, int>)&Open;
        var world = new ActorWorld(1, table);
        var contents = new Dictionary<string, byte[]>
        {
            ["Room.dll"] = RandomNumberGenerator.GetBytes(125000),
            ["Map.pak"] = [12, 13, 14],
            ["Map.utoc"] = [19, 20, 21],
            ["Map.ucas"] = [25, 26, 27, 28]
        };
        string build = Guid.NewGuid().ToString("N");
        var feature = new GameplayFeature("Room", "/Game/Room", null, "Room", "Map.pak",
            contents.ToDictionary(pair => pair.Key, pair => Convert.ToHexString(SHA256.HashData(pair.Value))),
            contents.ToDictionary(pair => pair.Key, pair => pair.Value.LongLength));
        feature.Validate();
        var catalog = new GameplayCatalog(1, build, "/Game/Lobby", [feature], []);
        world.TravelToFeature = id => catalog.Travel(world, id);
        world.DownloadGameplayFeature = (id, uri, progress, token) => catalog.Download(world, id, uri, progress, token);
        string parent = Path.Combine(Saved, "Features", build);
        string old = Path.Combine(Saved, "Features", Guid.NewGuid().ToString("N"), "Room");
        Directory.CreateDirectory(old);
        File.WriteAllText(Path.Combine(old, "Room.dll"), "prior");
        string stage = Path.Combine(parent, ".Room.partial");
        string target = Path.Combine(parent, "Room");
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        var uri = new Uri($"http://{listener.LocalEndpoint}/content");
        string prefix = $"/content/{build}/Room/";
        Task Download(IProgress<FeatureDownloadProgress>? progress = null, CancellationToken token = default)
            => world.DownloadFeatureAsync("room", uri, progress, token);
        Task Serve(params Reply[] replies) => Respond(listener, prefix, replies);

        Expect<ArgumentException>(() => Wait(world.DownloadFeatureAsync("missing", uri)));
        Expect<ArgumentException>(() => Wait(world.DownloadFeatureAsync("Room", new Uri("http://example.com"))));
        Expect<InvalidDataException>(() => GameplayDownload.Start(Guid.NewGuid().ToString("N"), feature, target, uri, null, default));
        Expect<IOException>(() => world.EnterFeature("Room"));
        var dll = contents["Room.dll"];
        using var cancel = new CancellationTokenSource();
        var server = Serve(new Reply("Room.dll", [1], Length: dll.Length + 1));
        Expect<InvalidDataException>(() => Wait(Download()));
        Wait(server);
        Check(!File.Exists(Path.Combine(stage, "Room.dll")), "Wrong length wrote data.");
        server = Serve(new Reply("Room.dll", dll[..15000], Length: dll.Length));
        Expect<OperationCanceledException>(() => Wait(Download(new Reporter(_ => cancel.Cancel()), cancel.Token)));
        Wait(server);
        string partial = Path.Combine(stage, "Room.dll");
        int offset = (int)new FileInfo(partial).Length;
        Check(offset is > 0 and <= 15000 && !Directory.Exists(target), "Bad partial download.");
        server = Serve(new Reply("Room.dll", [1], offset, "206 Partial Content", "Content-Range: bytes 0-0/1"));
        Expect<InvalidDataException>(() => Wait(Download()));
        Wait(server);
        Check(new FileInfo(partial).Length == offset, "Bad range changed partial bytes.");
        server = Serve(new Reply("Room.dll", dll[offset..50000], offset, "206 Partial Content",
                $"Content-Range: bytes {offset}-49999/{dll.Length}"),
            new Reply("Room.dll", dll[50000..], 50000, "206 Partial Content",
                $"Content-Range: bytes 50000-{dll.Length - 1}/{dll.Length}"),
            new Reply("Map.pak", [2, 3, 4]));
        Expect<InvalidDataException>(() => Wait(Download()));
        Wait(server);
        Check(!Directory.Exists(target) && File.ReadAllBytes(partial).SequenceEqual(dll), "Exposed an incomplete package.");
        server = Serve(new Reply("Map.pak", [], Status: "302 Found", Extra: "Location: http://example.com/"));
        Expect<HttpRequestException>(() => Wait(Download()));
        Wait(server);
        server = Serve(new Reply("Map.pak", [12], Length: 3));
        Expect<IOException>(() => Wait(Download()));
        Wait(server);
        Check(new FileInfo(Path.Combine(stage, "Map.pak")).Length == 1, "Truncation lost the resumable prefix.");
        File.WriteAllBytes(Path.Combine(stage, "Map.utoc"), [0, 0, 0]);
        server = Serve(new Reply("Map.pak", contents["Map.pak"], 1),
            new Reply("Map.utoc", [], 3, "416 Range Not Satisfiable", "Content-Range: bytes */3"),
            new Reply("Map.utoc", contents["Map.utoc"]), new Reply("Map.ucas", contents["Map.ucas"]));
        FeatureDownloadProgress last = default;
        Wait(Task.WhenAll(Download(new Reporter(p => last = p)), Download(), server));
        Check(last.CompletedFiles == 4 && last.TotalFiles == 4 && last.BytesReceived == last.TotalBytes &&
            !Directory.Exists(stage) && _mounts == 0 && _travels == 0, "Progress or implicit travel.");
        feature.Verify(target);
        Check(File.ReadAllText(Path.Combine(old, "Room.dll")) == "prior", "Overwrote another build.");
        world.EnterFeature("Room");
        Check(_mounts == 1 && _travels == 1, "Expected an explicit mount before travel.");
        File.WriteAllText(Path.Combine(target, "Room.dll"), "corrupt");
        Expect<InvalidDataException>(() => Wait(Download()));
        Directory.Move(target, target + ".removed");
        Expect<IOException>(() => Wait(Download()));
        Check(!listener.Pending(), "Unexpected HTTP request.");
        using var started = new ManualResetEventSlim();
        using var release = new ManualResetEventSlim();
        var next = catalog with { BuildId = Guid.NewGuid().ToString("N") };
        world.DownloadGameplayFeature = (id, url, progress, token) => next.Download(world, id, url, progress, token);
        server = Respond(listener, $"/content/{next.BuildId}/Room/", [new Reply("Room.dll", dll[..10000], Length: dll.Length)]);
        var pending = Download(new Reporter(_ =>
        {
            started.Set();
            Check(release.Wait(Timeout), "World teardown stalled.");
        }));
        Check(started.Wait(Timeout), "Download did not start.");
        world.Disconnect();
        release.Set();
        Expect<OperationCanceledException>(() => Wait(pending));
        Wait(server);
        Check(!Directory.Exists(Path.Combine(Saved, "Features", next.BuildId, "Room")), "Installed after disconnect.");
        Console.WriteLine("PASS: gameplay cancellation, Range, retries, checksums, atomic install, concurrency, mount and version isolation.");
    }

    private sealed record Reply(string File, byte[] Bytes, int Offset = 0, string Status = "200 OK",
        string? Extra = null, int? Length = null);

    private static async Task Respond(TcpListener listener, string prefix, Reply[] replies)
    {
        foreach (var reply in replies)
        {
            using var socket = await listener.AcceptTcpClientAsync().WaitAsync(Timeout);
            await using var stream = socket.GetStream();
            using var reader = new StreamReader(stream, Encoding.ASCII, leaveOpen: true);
            Check(await reader.ReadLineAsync() == $"GET {prefix}{reply.File} HTTP/1.1", "Unexpected URL.");
            string? range = null;
            while (await reader.ReadLineAsync() is { Length: > 0 } header)
                if (header.StartsWith("Range:", StringComparison.OrdinalIgnoreCase)) range = header[6..].Trim();
            Check(range == (reply.Offset == 0 ? null : $"bytes={reply.Offset}-"), $"Wrong Range for {reply.File}, expected offset {reply.Offset}, got '{range}'.");
            string response = $"HTTP/1.1 {reply.Status}\r\nConnection: close\r\nContent-Length: {reply.Length ?? reply.Bytes.Length}\r\n" +
                (reply.Extra == null ? "" : $"{reply.Extra}\r\n") + "\r\n";
            await stream.WriteAsync(Encoding.ASCII.GetBytes(response));
            await stream.WriteAsync(reply.Bytes);
        }
    }
}
