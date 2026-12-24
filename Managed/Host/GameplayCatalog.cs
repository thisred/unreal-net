#if ORBIT_STANDALONE
using System.Reflection;
using System.Runtime.Loader;
using System.Security.Cryptography;
using System.Text.Json;
using Orbit.Bindings;

namespace Orbit.Host;

// This catalog ships with the client. A package in Saved cannot add maps, change hashes
// or choose an assembly. Only a new base build can authorize a new combination in this phase.
internal sealed record GameplayCatalog(int Format, string BuildId, string Lobby, GameplayFeature[] Features,
    Dictionary<string, string> Shared)
{
    private static readonly string Root = Path.GetDirectoryName(typeof(GameModule).Assembly.Location)!;
#if ORBIT_EDITOR
    // A new prepare/compile can publish a new catalog between PIE sessions.
    internal static GameplayCatalog? Current => Read();
#else
    internal static GameplayCatalog? Current { get; } = Read();
#endif

    private static GameplayCatalog? Read()
    {
        var path = Path.Combine(Root, "Orbit.Features.json");
        if (!File.Exists(path)) return null;
        var catalog = JsonSerializer.Deserialize<GameplayCatalog>(File.ReadAllBytes(path));
        if (catalog is not { Format: 1, Features.Length: > 0 } || !Guid.TryParseExact(catalog.BuildId, "N", out _) ||
            string.IsNullOrWhiteSpace(catalog.Lobby))
            throw new InvalidDataException("Invalid Orbit.Features.json.");

        var ids = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var maps = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { catalog.Lobby };
        foreach (var feature in catalog.Features)
        {
            feature.Validate();
            if (!ids.Add(feature.Id) || !maps.Add(feature.Map))
                throw new InvalidDataException($"Duplicate gameplay id or map for {feature.Id}.");
        }
        return catalog;
    }

    // One copy of each application contract/library, even if its first consumer is a late-loaded mode.
    // This context is process-lived and must never resolve a dependency from a gameplay context.
    private sealed class ProjectLibraries : AssemblyLoadContext
    {
        internal static readonly ProjectLibraries Instance = new();
        private readonly Dictionary<string, string> _hashes = new(Current?.Shared ?? [], StringComparer.OrdinalIgnoreCase);

        internal Assembly? Resolve(AssemblyName name)
            => _hashes.ContainsKey(name.Name + ".dll") ? LoadFromAssemblyName(name) : null;

        protected override Assembly? Load(AssemblyName assemblyName)
        {
            if (GameModule.HostAssembly(assemblyName) is { } shared) return shared;
            string file = assemblyName.Name + ".dll";
            if (!_hashes.TryGetValue(file, out var expected)) return null;
            if (file != Path.GetFileName(file)) throw new InvalidDataException("Invalid shared DLL path.");
            byte[] image = File.ReadAllBytes(Path.Combine(Root, "Shared", file));
            if (!string.Equals(expected, Convert.ToHexString(SHA256.HashData(image)), StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException($"Shared library mismatch: {file}. Rebuild the base client.");
            return LoadFromStream(new MemoryStream(image, writable: false));
        }
    }

    internal static Assembly? ResolveShared(AssemblyName name) => ProjectLibraries.Instance.Resolve(name);

    private string DirectoryFor(ActorWorld world, GameplayFeature feature)
    {
#if ORBIT_EDITOR || ORBIT_SERVER
        return Path.Combine(Root, "Features", BuildId, feature.Id);
#else
        return Path.Combine(world.GetSavedDirectory(), "Features", BuildId, feature.Id);
#endif
    }

    internal GameplayFeature? Resolve(ActorWorld world)
    {
        string map = world.MapPackageName;
        return Array.Find(Features, f => string.Equals(f.Map, map, StringComparison.OrdinalIgnoreCase));
    }

    internal Dictionary<string, byte[]> ReadCode(ActorWorld world, GameplayFeature feature)
        => feature.ReadCode(DirectoryFor(world, feature));

    private GameplayFeature Find(string id)
        => Array.Find(Features, f => string.Equals(f.Id, id, StringComparison.OrdinalIgnoreCase))
            ?? throw new ArgumentException($"Unknown gameplay feature '{id}'.", nameof(id));

    internal Task Download(ActorWorld world, string id, Uri baseUri, IProgress<FeatureDownloadProgress>? progress,
        CancellationToken token)
    {
#if ORBIT_EDITOR || ORBIT_SERVER
        throw new NotSupportedException("Editor and dedicated server gameplay packages ship with their host.");
#else
        // Resolve the saved directory on the game thread. Worker code never calls into UE.
        var feature = Find(id);
        return GameplayDownload.Start(BuildId, feature, DirectoryFor(world, feature), baseUri, progress, token);
#endif
    }

    internal void Travel(ActorWorld world, string? id)
    {
        if (id == null)
        {
            world.OpenLevel(Lobby);
            return;
        }

        var feature = Find(id);
        var folder = DirectoryFor(world, feature);
        // Complete all checks before mounting or leaving the current world. The destination
        // reads and verifies the actual IL again, so no references cross world teardown.
        feature.Verify(folder);
        if (feature.Pak != null)
        {
            world.MountIoStoreChunk(Path.Combine(folder, feature.Pak));
            GameplayDownload.MarkMounted(folder);
        }
        world.OpenLevel(feature.Map, string.IsNullOrEmpty(feature.GameMode) ? null : feature.GameMode);
    }
}

internal sealed record GameplayFeature(string Id, string Map, string? GameMode, string Entry, string? Pak,
    Dictionary<string, string> Files, Dictionary<string, long>? Sizes = null)
{
    internal void Validate()
    {
        if (string.IsNullOrEmpty(Id) || !Id.All(c => char.IsAsciiLetterOrDigit(c) || c is '_' or '-') ||
            string.IsNullOrEmpty(Map) || string.IsNullOrEmpty(Entry) || Files == null || !Files.ContainsKey(Entry + ".dll") ||
            Files.Keys.Distinct(StringComparer.OrdinalIgnoreCase).Count() != Files.Count ||
            Sizes != null && (Sizes.Count != Files.Count || Sizes.Any(pair => pair.Value < 0 || !Files.ContainsKey(pair.Key))))
            throw new InvalidDataException($"Invalid gameplay entry '{Id}'.");
        var containers = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        if (Pak != null)
        {
            if (!Pak.EndsWith(".pak", StringComparison.Ordinal)) throw new InvalidDataException("Invalid pak name.");
            foreach (string ext in new[] { "pak", "utoc", "ucas" })
                containers.Add(Path.ChangeExtension(Pak, ext));
        }
        foreach (var (file, hash) in Files)
        {
            if (file.Length == 0 || file[0] == '.' || !file.All(c => char.IsAsciiLetterOrDigit(c) || c is '.' or '_' or '-') ||
                (!containers.Remove(file) && !file.EndsWith(".dll", StringComparison.Ordinal)) ||
                hash is not { Length: 64 } || !hash.All(char.IsAsciiHexDigit))
                throw new InvalidDataException($"Unexpected gameplay file '{file}'.");
        }
        if (containers.Count != 0) throw new InvalidDataException($"Incomplete IoStore group for {Id}.");
    }

    internal void Verify(string folder)
    {
        foreach (var (file, expected) in Files)
        {
            using var stream = File.OpenRead(Path.Combine(folder, file));
            Check(file, expected, SHA256.HashData(stream));
        }
    }

    internal Dictionary<string, byte[]> ReadCode(string folder)
    {
        var images = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (var (file, expected) in Files)
        {
            if (!file.EndsWith(".dll", StringComparison.Ordinal)) continue;
            byte[] image = File.ReadAllBytes(Path.Combine(folder, file));
            Check(file, expected, SHA256.HashData(image));
            images.Add(Path.GetFileNameWithoutExtension(file), image);
        }
        return images;
    }

    private void Check(string file, string expected, byte[] actual)
    {
        if (!string.Equals(expected, Convert.ToHexString(actual), StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException($"Package hash mismatch for {Id}/{file}.");
    }
}
#endif
