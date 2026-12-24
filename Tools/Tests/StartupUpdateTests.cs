#!/usr/bin/env dotnet
#:property DefineConstants=ORBIT_STANDALONE
#:property PublishAot=false
#:property TreatWarningsAsErrors=true
#:include ../../Managed/Host/StartupUpdate.cs
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Orbit.Host;

// dotnet run --file Tools/Tests/StartupUpdateTests.cs
if (!OperatingSystem.IsWindows()) throw new PlatformNotSupportedException("Win64 startup updates.");
if (args.Length != 0)
{
    string saved = Path.Combine(AppContext.BaseDirectory, "Saved");
    var first = StartupUpdate.Open(saved, Console.WriteLine);
    if (first != StartupUpdate.Open(saved, Console.WriteLine)) throw new Exception("Repeated check.");
    if (args[0] == "reject") first!.Reject(Console.WriteLine);
    var selected = StartupUpdate.Open(saved, Console.WriteLine);
    if (args[0] == "confirm") selected?.Confirm(Console.WriteLine);
    if ((selected?.Version ?? 0).ToString() != args[1]) throw new Exception($"Wrong selection, expected {args[1]}.");
    if (selected != null)
    {
        using var image = selected.OpenImage();
        using var copy = new MemoryStream();
        image.CopyTo(copy);
        if (image.CanWrite || !copy.ToArray().SequenceEqual(Image(selected.Version))) throw new Exception("Unexpected image.");
    }
    return;
}

static byte[] Image(int version) => Encoding.UTF8.GetBytes($"Fixture image {version}");

// Fresh processes exercise the real packaged-config lookup and crash recovery.
string root = Directory.CreateTempSubdirectory("OrbitStartup-").FullName;
string client = Path.Combine(root, "Client.dll");
string config = Path.Combine(root, "Orbit.Update.json");
string build = Guid.NewGuid().ToString("N");
string cache = Path.Combine(root, "Saved", "Updates", build);
using var key = ECDsa.Create(ECCurve.NamedCurves.nistP256);
string publicKey = Convert.ToBase64String(key.ExportSubjectPublicKeyInfo());

byte[] Manifest(int version, string? id = null, bool invalid = false, int? size = null)
{
    byte[] image = Image(version);
    byte[] payload = JsonSerializer.SerializeToUtf8Bytes(new
    {
        Format = 1, BuildId = id ?? build, Version = version, Size = size ?? image.Length,
        Sha256 = Convert.ToHexString(SHA256.HashData(image))
    });
    byte[] signature = key.SignData(payload, HashAlgorithmName.SHA256, DSASignatureFormat.IeeeP1363FixedFieldConcatenation);
    if (invalid) signature[0] ^= 1;
    return JsonSerializer.SerializeToUtf8Bytes(new { Payload = payload, Signature = signature });
}

void State(int highest, int confirmed, int previous)
{
    using var document = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(cache, "state.json")));
    var state = document.RootElement;
    if (state.GetProperty("Highest").GetInt32() != highest || state.GetProperty("Confirmed").GetInt32() != confirmed ||
        state.GetProperty("Previous").GetInt32() != previous || Directory.EnumerateFileSystemEntries(cache, "*.tmp").Any())
        throw new Exception($"Unexpected update state: {state}");
}

async Task Run(string action, int expected, params Reply[] replies)
{
    using var listener = new TcpListener(IPAddress.Loopback, 0);
    listener.Start();
    string url = $"http://127.0.0.1:{((IPEndPoint)listener.LocalEndpoint).Port}/updates/manifest.json";
    if (replies.Length != 0)
        File.WriteAllBytes(config, JsonSerializer.SerializeToUtf8Bytes(new
        {
            Format = 1, BuildId = build, ManifestUrl = url, PublicKey = publicKey, TimeoutSeconds = 1
        }));
    var info = new ProcessStartInfo("dotnet") { UseShellExecute = false, RedirectStandardOutput = true };
    info.ArgumentList.Add(client);
    info.ArgumentList.Add(action);
    info.ArgumentList.Add(expected.ToString());
    using var process = Process.Start(info) ?? throw new Exception("Failed to start test process.");
    var output = process.StandardOutput.ReadToEndAsync();
    using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(12));
    Task exit = process.WaitForExitAsync(deadline.Token);
    int count = 0;
    try
    {
        while (!exit.IsCompleted)
        {
            var next = listener.AcceptTcpClientAsync(deadline.Token).AsTask();
            if (await Task.WhenAny(exit, next) == exit) break;
            using var connection = await next;
            using var stream = connection.GetStream();
            using var reader = new StreamReader(stream);
            string? line = await reader.ReadLineAsync(deadline.Token);
            while (await reader.ReadLineAsync(deadline.Token) is { Length: > 0 }) { }
            if (count >= replies.Length || line != $"GET /updates/{replies[count].Path} HTTP/1.1")
                throw new Exception($"Unexpected request: {line}");
            var reply = replies[count++];
            if (reply.Stall)
            {
                await stream.WriteAsync("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n"u8.ToArray());
                await exit.WaitAsync(TimeSpan.FromSeconds(4));
                break;
            }
            string length = reply.NoLength ? "" : $"Content-Length: {reply.Length ?? reply.Bytes.Length}\r\n";
            string header = $"HTTP/1.1 {reply.Status} Test\r\n{length}Connection: close\r\nLocation: /redirected\r\n\r\n";
            await stream.WriteAsync(Encoding.ASCII.GetBytes(header).Concat(reply.Bytes).ToArray());
        }
        await exit;
        if (process.ExitCode != 0 || count != replies.Length)
            throw new Exception($"Failed {action}, expected {expected}, requests {count}/{replies.Length}: {await output}");
    }
    finally
    {
        if (!process.HasExited) process.Kill();
    }
}

Reply Offer(int version) => new("manifest.json", Manifest(version));
static Reply Dll(int version) => new($"{version}/Orbit.Game.dll", Image(version));
try
{
    string program = typeof(StartupUpdate).Assembly.Location;
    File.Copy(program, client);
    File.Copy(Path.ChangeExtension(program, "runtimeconfig.json"), Path.ChangeExtension(client, "runtimeconfig.json"));
    await Run("none", 0);
    File.WriteAllText(config, "{}");
    await Run("none", 0);
    await Run("confirm", 2, Offer(2), Dll(2));
    State(2, 2, 0);
    await Run("confirm", 2, new Reply("manifest.json", [], Status: 503));
    await Run("confirm", 2, Offer(1));
    await Run("confirm", 2, Offer(2));
    Console.WriteLine("PASS  Optional configuration, signed install, confirmed cache, one check and rollback protection.");
    string stateFile = Path.Combine(cache, "state.json");
    byte[] initial = File.ReadAllBytes(stateFile);

    await Run("confirm", 2, new Reply("manifest.json", Manifest(3, invalid: true)));
    await Run("confirm", 2, new Reply("manifest.json", Manifest(3, Guid.NewGuid().ToString("N"))));
    await Run("confirm", 2, new Reply("manifest.json", Manifest(3, size: 64 * 1024 * 1024 + 1)));
    await Run("confirm", 2, new Reply("manifest.json", new byte[16385], NoLength: true));
    await Run("confirm", 2, Offer(3) with { Status = 302 });
    await Run("confirm", 2, Offer(3), Dll(3) with { Status = 302 });
    await Run("confirm", 2, Offer(3), Dll(3) with { Bytes = Image(2) });
    await Run("confirm", 2, Offer(3), Dll(3) with { Bytes = [1], Length = Image(3).Length });
    await Run("confirm", 2, Offer(3), Dll(3) with { Bytes = [.. Image(3), 0], NoLength = true });
    await Run("confirm", 2, Offer(3), Dll(3) with { Stall = true });
    State(2, 2, 0);
    if (Directory.Exists(Path.Combine(cache, "3"))) throw new Exception("Partial install.");
    Console.WriteLine("PASS  Invalid signature, wrong build, bounds, redirects, digest, short stream, surplus data and timeout.");

    await Run("reject", 2, Offer(3), Dll(3));
    State(3, 2, 0);
    await Run("confirm", 2, Offer(3));
    await Run("crash", 4, Offer(4), Dll(4));
    State(4, 2, 0);
    await Run("confirm", 2, Offer(4));
    await Run("confirm", 5, Offer(5), Dll(5));
    State(5, 5, 2);
    await Run("reject", 2, Offer(5));
    State(5, 2, 0);
    Console.WriteLine("PASS  Immediate fallback, unconfirmed process exit, rejected cached version and recovery.");

    await Run("confirm", 6, Offer(6), Dll(6));
    State(6, 6, 2);
    byte[] latest = File.ReadAllBytes(stateFile);
    File.Delete(stateFile);
    await Run("confirm", 0, Offer(5));
    File.WriteAllBytes(stateFile, initial);
    await Run("confirm", 0, Offer(5));
    File.WriteAllBytes(stateFile, latest);
    File.WriteAllBytes(Path.Combine(cache, "6", "Orbit.Game.dll"), Image(5));
    await Run("confirm", 2, Offer(5));
    File.WriteAllBytes(Path.Combine(cache, "2", "manifest.json"), Manifest(2, invalid: true));
    await Run("confirm", 0, Offer(6));
    State(6, 6, 2);
    Console.WriteLine("PASS  Missing or stale state, damaged DLLs, cached signatures and built-in fallback.");
}
finally
{
    Directory.Delete(root, recursive: true);
}

internal sealed record Reply(string Path, byte[] Bytes, int Status = 200, int? Length = null,
    bool NoLength = false, bool Stall = false);
