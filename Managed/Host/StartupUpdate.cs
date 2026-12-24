#if ORBIT_STANDALONE && !ORBIT_EDITOR && !ORBIT_SERVER
using System.Globalization;
using System.Net;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace Orbit.Host;

// One process-wide selection. Each world loads the exact bytes verified here into its own context.
internal sealed class StartupUpdate
{
    private const int MaxJson = 16 * 1024;
    private const int MaxImage = 64 * 1024 * 1024;
    private const string Image = "Orbit.Game.dll";
    private static readonly object Gate = new();
    private static bool _checked;
    private static StartupUpdate? _selected;

    private sealed record Settings(int Format, string BuildId, string ManifestUrl, string PublicKey, int TimeoutSeconds);
    private sealed record Envelope(byte[] Payload, byte[] Signature);
    private sealed record Release(int Format, string BuildId, int Version, int Size, string Sha256);
    // Highest advances before executing any new code. A crash before Confirm leaves
    // Confirmed and Previous untouched and the failed version cannot be offered again.
    private sealed record State(int Format, int Highest, int Confirmed, int Previous);
    private static readonly JsonSerializerOptions Json = new()
    {
        MaxDepth = 4, AllowDuplicateProperties = false, RespectNullableAnnotations = true,
        RespectRequiredConstructorParameters = true, UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow
    };

    private readonly Settings _settings;
    private readonly string _root;
    private readonly byte[] _image;
    private State _state;
    internal int Version { get; }
    internal Stream OpenImage() => new MemoryStream(_image, writable: false);

    private StartupUpdate(Settings settings, string root, State state, int version, byte[] image)
        => (_settings, _root, _state, Version, _image) = (settings, root, state, version, image);

    internal static StartupUpdate? Open(string savedDirectory, Action<string> log)
    {
        lock (Gate)
        {
            if (_checked) return _selected;
            _checked = true;
            if (!OperatingSystem.IsWindows() || RuntimeInformation.ProcessArchitecture != Architecture.X64) return null;
            try
            {
                string app = Path.GetDirectoryName(typeof(StartupUpdate).Assembly.Location)!;
                string path = Path.Combine(app, "Orbit.Update.json");
                if (!File.Exists(path)) return null;
                var settings = Parse<Settings>(Read(path, MaxJson));
                if (settings.Format != 1 || settings.TimeoutSeconds is < 1 or > 30 || settings.BuildId.Length != 32 ||
                    !Guid.TryParseExact(settings.BuildId, "N", out var id) || !Path.IsPathFullyQualified(savedDirectory))
                    throw new InvalidDataException("Invalid Orbit.Update.json.");
                string root = Child(Child(savedDirectory, "Updates"), id.ToString("N"));
                var state = ReadState(root);
                try
                {
                    var url = new Uri(settings.ManifestUrl, UriKind.Absolute);
                    bool local = url.IsLoopback && (url.HostNameType != UriHostNameType.Dns ||
                        url.Host.Equals("localhost", StringComparison.OrdinalIgnoreCase));
                    if (url.UserInfo.Length != 0 || url.Fragment.Length != 0 || url.Host.Length == 0 ||
                        (url.Scheme != Uri.UriSchemeHttps && !(url.Scheme == Uri.UriSchemeHttp && local)))
                        throw new InvalidDataException("Expected HTTPS or loopback HTTP.");
                    using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(settings.TimeoutSeconds));
                    using var client = new HttpClient(new SocketsHttpHandler
                    {
                        AllowAutoRedirect = false, UseCookies = false, UseProxy = !local,
                        MaxResponseHeadersLength = 16, MaxResponseDrainSize = 0
                    });
                    byte[] manifest = Download(client, url, MaxJson, exact: false, timeout.Token);
                    var release = Verify(settings, manifest);
                    if (release.Version > state.Highest)
                    {
                        var source = new Uri(url, $"{Number(release.Version)}/{Image}");
                        byte[] bytes = Download(client, source, release.Size, exact: true, timeout.Token);
                        VerifyImage(release, bytes);
                        using var lease = Acquire(root, state);
                        Install(root, release.Version, manifest, bytes);
                        state = Save(root, state with { Highest = release.Version });
                        log($"Orbit update installed {release.Version}, awaiting world startup.");
                        return _selected = new StartupUpdate(settings, root, state, release.Version, bytes);
                    }
                    if (release.Version < state.Highest)
                        log($"Orbit update ignored rollback from {state.Highest} to {release.Version}.");
                }
                catch (Exception error)
                {
                    log($"Orbit update check failed: {error.Message}");
                }
                // Another client may have confirmed or rejected a release during the request.
                return _selected = Cached(settings, root, ReadState(root), log);
            }
            catch (Exception error)
            {
                log($"Orbit update unavailable: {error.Message}");
                return null;
            }
        }
    }

    internal void Confirm(Action<string> log)
    {
        lock (Gate)
        {
            if (_selected != this || Version != _state.Highest || Version <= _state.Confirmed) return;
            try
            {
                using var lease = Acquire(_root, _state);
                _state = Save(_root, _state with { Confirmed = Version, Previous = _state.Confirmed });
                log($"Orbit update confirmed {Version}.");
            }
            catch (Exception error)
            {
                log($"Orbit update could not confirm {Version}: {error.Message}");
            }
        }
    }

    internal void Reject(Action<string> log)
    {
        lock (Gate)
        {
            if (_selected != this) return;
            _selected = null;
            log($"Orbit update rejected {Version}.");
            try
            {
                // New installations are pending by default. A previously accepted
                // image can also fail at load or on a later world's StartWorld.
                if (Version == _state.Confirmed || Version == _state.Previous)
                {
                    using var lease = Acquire(_root, _state);
                    _state = Save(_root, _state with
                    {
                        Confirmed = Version == _state.Confirmed ? _state.Previous : _state.Confirmed,
                        Previous = 0
                    });
                }
            }
            catch (Exception error)
            {
                log($"Orbit update could not persist rejection: {error.Message}");
            }
            _selected = Cached(_settings, _root, _state, log, Version);
        }
    }

    private static StartupUpdate? Cached(Settings settings, string root, State state, Action<string> log, int rejected = 0)
    {
        foreach (int version in new[] { state.Confirmed, state.Previous })
        {
            if (version == 0 || rejected != 0 && version >= rejected) continue;
            try
            {
                string directory = Path.Combine(root, Number(version));
                RejectLink(directory);
                var release = Verify(settings, Read(Path.Combine(directory, "manifest.json"), MaxJson));
                if (release.Version != version) throw new InvalidDataException("Cached version mismatch.");
                byte[] bytes = Read(Path.Combine(directory, Image), release.Size);
                VerifyImage(release, bytes);
                log($"Orbit update using cached {version}.");
                return new StartupUpdate(settings, root, state, version, bytes);
            }
            catch (Exception error)
            {
                log($"Orbit update skipped cache {version}: {error.Message}");
            }
        }
        log("Orbit update using built-in game.");
        return null;
    }

    private static Release Verify(Settings settings, byte[] manifest)
    {
        var envelope = Parse<Envelope>(manifest);
        using var signer = ECDsa.Create();
        byte[] key = Convert.FromBase64String(settings.PublicKey);
        signer.ImportSubjectPublicKeyInfo(key, out int consumed);
        if (consumed != key.Length || signer.ExportParameters(false).Curve.Oid.Value != ECCurve.NamedCurves.nistP256.Oid.Value ||
            envelope.Signature.Length != 64 || !signer.VerifyData(envelope.Payload, envelope.Signature, HashAlgorithmName.SHA256,
                DSASignatureFormat.IeeeP1363FixedFieldConcatenation))
            throw new InvalidDataException("Invalid update signature.");
        var release = Parse<Release>(envelope.Payload);
        if (release.Format != 1 || !release.BuildId.Equals(settings.BuildId, StringComparison.OrdinalIgnoreCase) ||
            release.Version <= 0 || release.Size is <= 0 or > MaxImage ||
            release.Sha256.Length != 64 || !release.Sha256.All(char.IsAsciiHexDigit))
            throw new InvalidDataException("Invalid update payload or BuildId.");
        return release;
    }

    private static void VerifyImage(Release release, byte[] bytes)
    {
        if (release.Size != bytes.Length ||
            !release.Sha256.Equals(Convert.ToHexString(SHA256.HashData(bytes)), StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Update size or SHA-256 mismatch.");
    }

    // The same deadline covers both requests, including DNS, headers and streamed bodies.
    private static byte[] Download(HttpClient client, Uri url, int limit, bool exact, CancellationToken token)
        => ReceiveAsync(client, url, limit, exact, token).WaitAsync(token).GetAwaiter().GetResult();

    private static async Task<byte[]> ReceiveAsync(HttpClient client, Uri url, int limit, bool exact, CancellationToken token)
    {
        using var response = await client.GetAsync(url, HttpCompletionOption.ResponseHeadersRead, token).ConfigureAwait(false);
        if (response.StatusCode != HttpStatusCode.OK || response.Content.Headers.ContentEncoding.Count != 0 ||
            response.Content.Headers.ContentLength is long length && (length <= 0 || length > limit || exact && length != limit))
            throw new InvalidDataException($"Unexpected HTTP response ({(int)response.StatusCode}).");
        await using var stream = await response.Content.ReadAsStreamAsync(token).ConfigureAwait(false);
        var bytes = new byte[limit];
        int count = await stream.ReadAtLeastAsync(bytes, limit, throwOnEndOfStream: false, token).ConfigureAwait(false);
        if (count == 0 || exact && count != limit ||
            count == limit && await stream.ReadAsync(new byte[1], token).ConfigureAwait(false) != 0)
            throw new InvalidDataException("Invalid download length.");
        return count == limit ? bytes : bytes[..count];
    }

    private static string Number(int version) => version.ToString(CultureInfo.InvariantCulture);
    private static T Parse<T>(byte[] bytes) where T : class =>
        JsonSerializer.Deserialize<T>(bytes, Json) ?? throw new InvalidDataException("Missing update data.");

    private static string Child(string parent, string name)
    {
        string path = Directory.CreateDirectory(Path.Combine(parent, name)).FullName;
        RejectLink(path);
        return path;
    }

    private static void RejectLink(string path)
    {
        if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            throw new InvalidDataException("Unexpected update link.");
    }

    private static byte[] Read(string path, int limit)
    {
        RejectLink(path);
        using var stream = File.OpenRead(path);
        if (stream.Length <= 0 || stream.Length > limit) throw new InvalidDataException("Invalid update file size.");
        var data = new byte[stream.Length];
        stream.ReadExactly(data);
        return data;
    }

    private static State ReadState(string root)
    {
        string path = Path.Combine(root, "state.json");
        var state = File.Exists(path) ? Parse<State>(Read(path, MaxJson)) : new State(1, 0, 0, 0);
        if (state.Format != 1 || state.Previous < 0 || state.Confirmed < state.Previous || state.Highest < state.Confirmed ||
            state.Previous != 0 && state.Confirmed == state.Previous)
            throw new InvalidDataException("Invalid update state.");
        // A surviving installation can raise the floor after a crash between the two
        // atomic moves, or after state.json was lost or replaced by a stale copy.
        // A directory name alone never authorizes loading a DLL.
        foreach (string folder in Directory.EnumerateDirectories(root))
        {
            string name = Path.GetFileName(folder);
            if (int.TryParse(name, NumberStyles.None, CultureInfo.InvariantCulture, out int version) &&
                version > state.Highest && name == Number(version))
                state = new State(1, version, 0, 0);
        }
        return state;
    }

    // Serialize short commits across clients sharing a Saved folder. Network I/O
    // and gameplay never hold this handle, and stale clients cannot overwrite state.
    private static FileStream Acquire(string root, State expected)
    {
        var lease = File.Open(Path.Combine(root, ".lock"), FileMode.OpenOrCreate, FileAccess.Write, FileShare.None);
        try
        {
            if (ReadState(root) != expected) throw new IOException("Update state changed in another process.");
            return lease;
        }
        catch
        {
            lease.Dispose();
            throw;
        }
    }

    private static void Write(string path, byte[] bytes)
    {
        using var stream = File.Open(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        stream.Write(bytes);
        stream.Flush(flushToDisk: true);
    }

    private static State Save(string root, State state)
    {
        string temporary = Path.Combine(root, $"{Guid.NewGuid():N}.tmp");
        try
        {
            Write(temporary, JsonSerializer.SerializeToUtf8Bytes(state));
            File.Move(temporary, Path.Combine(root, "state.json"), overwrite: true);
            return state;
        }
        finally { File.Delete(temporary); }
    }

    private static void Install(string root, int version, byte[] manifest, byte[] bytes)
    {
        string staging = Child(root, $"{Guid.NewGuid():N}.tmp");
        string dll = Path.Combine(staging, Image);
        string record = Path.Combine(staging, "manifest.json");
        try
        {
            Write(record, manifest);
            Write(dll, bytes);
            Directory.Move(staging, Path.Combine(root, Number(version)));
        }
        catch
        {
            File.Delete(record);
            File.Delete(dll);
            Directory.Delete(staging);
            throw;
        }
    }
}
#endif
