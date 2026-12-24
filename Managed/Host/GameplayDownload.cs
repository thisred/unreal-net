#if ORBIT_STANDALONE
using System.Collections.Concurrent;
using System.Net;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using Orbit.Bindings;

namespace Orbit.Host;

// Install only a package pinned in the host's own catalog. No remote manifests, filenames or code loading.
internal static class GameplayDownload
{
    private sealed class Install
    {
        internal readonly SemaphoreSlim Gate = new(1);
        internal volatile bool Mounted;
    }

    private static readonly ConcurrentDictionary<string, Install> Installs = new(StringComparer.OrdinalIgnoreCase);
    private static readonly HttpClient Client = new(new SocketsHttpHandler
    {
        AllowAutoRedirect = false,
        UseCookies = false,
        PooledConnectionLifetime = TimeSpan.FromMinutes(5)
    });

    internal static void MarkMounted(string directory)
        => Installs.GetOrAdd(Path.GetFullPath(directory), static _ => new()).Mounted = true;

    internal static Task Start(string buildId, GameplayFeature feature, string directory, Uri baseUri,
        IProgress<FeatureDownloadProgress>? progress, CancellationToken token)
    {
        if (!baseUri.IsAbsoluteUri || string.IsNullOrEmpty(baseUri.Host) ||
            !(baseUri.Scheme == Uri.UriSchemeHttps || (baseUri.Scheme == Uri.UriSchemeHttp && baseUri.IsLoopback)) ||
            baseUri.UserInfo.Length != 0 || baseUri.Query.Length != 0 || baseUri.Fragment.Length != 0)
            throw new ArgumentException("Use an HTTPS directory URL (loopback HTTP is allowed for testing).", nameof(baseUri));
        string target = Path.GetFullPath(directory);
        string parent = Path.GetDirectoryName(target) ?? throw new InvalidDataException("Missing gameplay build directory.");
        if (!Guid.TryParseExact(buildId, "N", out _) || Path.GetFileName(parent) != buildId ||
            Path.GetFileName(target) != feature.Id)
            throw new InvalidDataException("Gameplay package does not belong to this build.");
        var source = new Uri($"{baseUri.AbsoluteUri.TrimEnd('/')}/{buildId}/{feature.Id}/");
        return Task.Run(() => InstallAsync(feature, target, parent, source, progress, token), token);
    }

    private static async Task InstallAsync(GameplayFeature feature, string target, string parent, Uri source,
        IProgress<FeatureDownloadProgress>? progress, CancellationToken token)
    {
        var install = Installs.GetOrAdd(target, static _ => new());
        await install.Gate.WaitAsync(token);
        try
        {
            string staging = Path.Combine(parent, $".{feature.Id}.partial");
            RejectLink(Path.GetDirectoryName(parent)!);
            RejectLink(parent);
            Directory.CreateDirectory(parent);
            string lease = Path.Combine(parent, $".{feature.Id}.lock");
            RejectLink(lease);
            using var exclusive = new FileStream(lease, FileMode.OpenOrCreate, FileAccess.Write, FileShare.None,
                1, FileOptions.DeleteOnClose);
            RejectLink(target);
            bool installed = Directory.Exists(target);
            if (!installed && install.Mounted)
                throw new IOException($"A mounted gameplay package cannot be replaced: {feature.Id}.");
            string folder = installed ? target : staging;
            RejectLink(folder);
            if (!installed) Directory.CreateDirectory(folder);
            foreach (var item in Directory.EnumerateFileSystemEntries(folder))
            {
                RejectLink(item);
                if (!feature.Files.ContainsKey(Path.GetFileName(item)) || !File.Exists(item))
                    throw new InvalidDataException($"Unexpected file in gameplay package: {item}.");
            }

            int completed = 0;
            foreach (var (leaf, hash) in feature.Files)
            {
                token.ThrowIfCancellationRequested();
                string file = Path.Combine(folder, leaf);
                void Report(long bytes, long? total) => progress?.Report(new(feature.Id, leaf, bytes, total,
                    completed, feature.Files.Count));
                if (!await MatchesAsync(file, hash, token))
                {
                    // Published folders are immutable, including those installed externally or already mounted.
                    if (installed) throw new InvalidDataException($"Package hash mismatch for {feature.Id}/{leaf}.");
                    await FetchAsync(new Uri(source, leaf), file, hash, feature.Sizes?[leaf], Report, token);
                }
                completed++;
                long length = new FileInfo(file).Length;
                Report(length, length);
            }
            token.ThrowIfCancellationRequested();
            // Same-volume, non-overwriting rename. EnterFeature never observes a partially installed group.
            if (!installed) Directory.Move(staging, target);
        }
        finally { install.Gate.Release(); }
    }

    private static void RejectLink(string path)
    {
        FileAttributes attributes;
        try { attributes = File.GetAttributes(path); }
        catch (FileNotFoundException) { return; }
        catch (DirectoryNotFoundException) { return; }
        if ((attributes & FileAttributes.ReparsePoint) != 0)
            throw new IOException($"Linked gameplay paths are not supported: {path}.");
    }

    private static async Task<bool> MatchesAsync(string file, string hash, CancellationToken token)
    {
        if (!File.Exists(file)) return false;
        await using var input = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.Read, 65536,
            FileOptions.Asynchronous | FileOptions.SequentialScan);
        return hash.Equals(Convert.ToHexString(await SHA256.HashDataAsync(input, token)), StringComparison.OrdinalIgnoreCase);
    }

    private static async Task FetchAsync(Uri uri, string file, string hash, long? expectedLength, Action<long, long?> report,
        CancellationToken token)
    {
        long offset = File.Exists(file) ? new FileInfo(file).Length : 0;
        while (true)
        {
            using var request = new HttpRequestMessage(HttpMethod.Get, uri);
            if (offset > 0) request.Headers.Range = new RangeHeaderValue(offset, null);
            using var response = await Client.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, token);
            if (offset > 0 && response.StatusCode == HttpStatusCode.RequestedRangeNotSatisfiable)
            {
                offset = 0;
                continue;
            }

            long? end = response.Content.Headers.ContentLength;
            long? total = end;
            if (response.StatusCode == HttpStatusCode.PartialContent)
            {
                var range = response.Content.Headers.ContentRange;
                if (offset == 0 || range == null || !range.Unit.Equals("bytes", StringComparison.OrdinalIgnoreCase) ||
                    range.From != offset || range.To == null || range.Length == null || range.To < offset ||
                    range.To >= range.Length || (end.HasValue && end != range.To - offset + 1))
                    throw new InvalidDataException($"Invalid gameplay Content-Range for {uri.AbsolutePath}.");
                end = range.To + 1;
                total = range.Length;
            }
            else if (response.StatusCode == HttpStatusCode.OK)
            {
                // A server without Range support returned a fresh full response.
                offset = 0;
            }
            else throw new HttpRequestException($"Gameplay download returned {(int)response.StatusCode}.",
                null, response.StatusCode);

            // Current builds pin file sizes before any network data is written.
            // Legacy catalogs have only hashes and need a declared response length.
            if (response.Content.Headers.ContentEncoding.Count != 0 ||
                expectedLength.HasValue && total.HasValue && total != expectedLength ||
                !total.HasValue && !expectedLength.HasValue)
                throw new InvalidDataException($"Unexpected gameplay payload size or encoding: {uri.AbsolutePath}.");
            total ??= expectedLength;
            end ??= total;
            await CopyAsync(response.Content, file, offset, end, total, report, token);
            if (end is long next && next < total)
            {
                offset = next;
                continue;
            }
            if (await MatchesAsync(file, hash, token)) return;

            // A stale prefix can be repaired by one clean request. Never expose mismatched bytes.
            File.Delete(file);
            if (offset == 0)
                throw new InvalidDataException($"Gameplay content does not match this build: {uri.AbsolutePath}.");
            offset = 0;
        }
    }

    private static async Task CopyAsync(HttpContent content, string file, long offset, long? end, long? total,
        Action<long, long?> report, CancellationToken token)
    {
        using var idle = CancellationTokenSource.CreateLinkedTokenSource(token);
        await using var input = await content.ReadAsStreamAsync(token);
        await using var output = new FileStream(file, offset == 0 ? FileMode.Create : FileMode.Append,
            FileAccess.Write, FileShare.None, 65536, FileOptions.Asynchronous | FileOptions.SequentialScan);
        if (output.Position != offset) throw new IOException("Gameplay download prefix changed.");
        var buffer = new byte[65536];
        long received = offset;
        while (true)
        {
            token.ThrowIfCancellationRequested();
            idle.CancelAfter(TimeSpan.FromSeconds(60));
            int count = await input.ReadAsync(buffer, idle.Token);
            if (count == 0) break;
            received += count;
            if (received > end) throw new InvalidDataException("Gameplay response exceeded declared size.");
            await output.WriteAsync(buffer.AsMemory(0, count), token);
            report(received, total);
        }
        if (end.HasValue && end.Value != received) throw new EndOfStreamException("Truncated gameplay response.");
    }
}
#endif
