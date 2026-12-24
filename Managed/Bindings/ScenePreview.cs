using System.Text;

namespace Orbit.Bindings;

/// <summary>Opt in a static, parameterless ScenePreview factory for local builds. A generated Actor
/// automatically displays its own preview in editor worlds. Use a simple file stem, without extension.</summary>
[AttributeUsage(AttributeTargets.Method, Inherited = false)]
public sealed class EditorPreviewAttribute(string name) : Attribute
{
    public string Name { get; } = name;
    /// <summary>Name of an optional float UProperty on the actor that scales preview light intensity.</summary>
    public string? LightScaleProperty { get; set; }
}

/// <summary>
/// Builds an editor preview without a running game host. Node indices follow insertion order.
/// Use -1 for the scene root, or the index of an earlier node for a local transform.
/// </summary>
public sealed class ScenePreview
{
    private enum Kind : byte { Pivot, Mesh, Instances, BoxCollision, Text, PointLight }

    private readonly List<byte[]> _materials = [];
    private readonly List<byte[]> _nodes = [];
    private readonly byte[] _header;
    private int _bytes = 2 * sizeof(int); // Material and node counts.

    public ScenePreview(string commonTag = "")
    {
        _header = Encode(w =>
        {
            w.Write(0x554E5001); // UNP, version 1
            w.FString(commonTag);
        });
    }

    public int NodeCount => _nodes.Count;

    /// <summary>Register a material by full UE object path and return its zero-based index.</summary>
    public int AddMaterial(string assetPath, IReadOnlyDictionary<string, FLinearColor>? vectors = null,
        IReadOnlyDictionary<string, float>? scalars = null)
    {
        if (_materials.Count >= 4096) throw new InvalidOperationException("Too many preview materials.");
        _materials.Add(Encode(w =>
        {
            w.Asset(assetPath);
            w.Parameters(vectors, w.Color);
            w.Parameters(scalars, w.Number);
        }));
        return _materials.Count - 1;
    }

    public int AddPivot(FTransform local, int parent = -1, string tag = "") =>
        AddNode(Kind.Pivot, local, parent, tag);

    /// <summary>Use a full UE object path and -1 to keep the mesh's default material.</summary>
    public int AddMesh(FTransform local, string assetPath, int materialIndex = -1,
        string collisionProfile = "NoCollision", bool hidden = false, bool castShadow = false,
        int parent = -1, string tag = "") =>
        AddNode(Kind.Mesh, local, parent, tag,
            w => Mesh(w, assetPath, materialIndex, collisionProfile, hidden, castShadow));

    /// <summary>Instance transforms are relative to the mesh component.</summary>
    public int AddInstances(FTransform local, string assetPath, IReadOnlyList<FTransform> instances,
        int materialIndex = -1, string collisionProfile = "NoCollision", bool hidden = false,
        bool castShadow = false, int parent = -1, string tag = "")
    {
        ArgumentNullException.ThrowIfNull(instances);
        ArgumentOutOfRangeException.ThrowIfGreaterThan(instances.Count, 65536);
        return AddNode(Kind.Instances, local, parent, tag, w =>
        {
            Mesh(w, assetPath, materialIndex, collisionProfile, hidden, castShadow);
            w.Write(instances.Count);
            foreach (var transform in instances) w.Transform(transform);
        });
    }

    /// <summary>Extent is the unscaled half-size in centimetres.</summary>
    public int AddBoxCollision(FTransform local, FVector extent, int parent = -1, string tag = "")
    {
        if (extent.X < 0 || extent.Y < 0 || extent.Z < 0)
            throw new ArgumentOutOfRangeException(nameof(extent));
        return AddNode(Kind.BoxCollision, local, parent, tag, w => w.Vector(extent));
    }

    public int AddText(FTransform local, string text, float height, FLinearColor color,
        int parent = -1, string tag = "") =>
        AddNode(Kind.Text, local, parent, tag, w =>
        {
            ArgumentOutOfRangeException.ThrowIfNegativeOrZero(height);
            w.FString(text);
            w.Number(height);
            w.Color(color);
        });

    /// <summary>A zero falloff exponent selects inverse-square falloff.</summary>
    public int AddPointLight(FTransform local, FLinearColor color, float intensity, float radius,
        float falloffExponent = 0, bool castShadows = false, int parent = -1, string tag = "") =>
        AddNode(Kind.PointLight, local, parent, tag, w =>
        {
            ArgumentOutOfRangeException.ThrowIfNegativeOrZero(radius);
            ArgumentOutOfRangeException.ThrowIfNegative(falloffExponent);
            w.Color(color);
            w.Number(intensity);
            w.Number(radius);
            w.Number(falloffExponent);
            w.Write(castShadows);
        });

    /// <summary>Publish a complete file in one rename. A failed write leaves the previous preview intact.</summary>
    public void Write(string path)
    {
        string target = Path.GetFullPath(path);
        string directory = Path.GetDirectoryName(target)!;
        Directory.CreateDirectory(directory);
        string temp = Path.Combine(directory, Path.GetRandomFileName());
        var stream = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        try
        {
            using (var file = new BinaryWriter(stream))
            {
                file.Write(_header);
                file.Write(_materials.Count);
                foreach (var material in _materials) file.Write(material);
                file.Write(_nodes.Count);
                foreach (var node in _nodes) file.Write(node);
            }
            File.Move(temp, target, overwrite: true);
        }
        finally
        {
            File.Delete(temp);
        }
    }

    private int AddNode(Kind kind, FTransform local, int parent, string tag, Action<Archive>? payload = null)
    {
        if (parent < -1 || parent >= NodeCount) throw new ArgumentOutOfRangeException(nameof(parent));
        if (NodeCount >= 65536) throw new InvalidOperationException("Too many preview nodes.");
        _nodes.Add(Encode(w =>
        {
            w.Write((byte)kind);
            w.Write(parent);
            w.FString(tag);
            w.Transform(local);
            payload?.Invoke(w);
        }));
        return NodeCount - 1;
    }

    private void Mesh(Archive w, string assetPath, int materialIndex, string collisionProfile,
        bool hidden, bool castShadow)
    {
        if (materialIndex < -1 || materialIndex >= _materials.Count)
            throw new ArgumentOutOfRangeException(nameof(materialIndex));
        w.Asset(assetPath);
        w.Write(materialIndex);
        w.FString(collisionProfile);
        w.Write(hidden);
        w.Write(castShadow);
    }

    // Snapshot each record on insertion. A failed validation leaves the builder unchanged.
    private byte[] Encode(Action<Archive> encode)
    {
        using var stream = new MemoryStream();
        using var writer = new Archive(stream);
        encode(writer);
        if (_bytes + stream.Length > 32 * 1024 * 1024)
            throw new InvalidOperationException("Preview exceeds 32 MiB.");
        _bytes += (int)stream.Length;
        return stream.ToArray();
    }

    private sealed class Archive(Stream output) : BinaryWriter(output, Utf16, leaveOpen: true)
    {
        private static readonly UnicodeEncoding Utf16 = new(false, false, true);

        public void FString(string value)
        {
            ArgumentNullException.ThrowIfNull(value);
            if (value.Length > 1023 || value.Contains('\0'))
                throw new ArgumentException("Invalid preview string.", nameof(value));
            Write(-(value.Length + 1)); // UE wide string length includes the terminating UTF-16 code unit.
            Write(value.AsSpan());
            Write((ushort)0);
        }

        public void Asset(string path)
        {
            ArgumentException.ThrowIfNullOrWhiteSpace(path);
            int dot = path.LastIndexOf('.');
            if (!(path.StartsWith("/Game/", StringComparison.OrdinalIgnoreCase) ||
                  path.StartsWith("/Engine/", StringComparison.OrdinalIgnoreCase)) ||
                dot <= path.LastIndexOf('/') + 1 || dot == path.Length - 1)
                throw new ArgumentException("Expected a full /Game/ or /Engine/ object path.", nameof(path));
            FString(path);
        }

        public void Parameters<T>(IReadOnlyDictionary<string, T>? parameters, Action<T> write)
        {
            ArgumentOutOfRangeException.ThrowIfGreaterThan(parameters?.Count ?? 0, 256);
            Write(parameters?.Count ?? 0);
            if (parameters == null) return;
            foreach (var (name, value) in parameters)
            {
                ArgumentException.ThrowIfNullOrWhiteSpace(name);
                FString(name);
                write(value);
            }
        }

        public void Number(float value)
        {
            if (!float.IsFinite(value)) throw new ArgumentOutOfRangeException(nameof(value));
            Write(value);
        }

        public void Color(FLinearColor color)
        {
            color.Validate();
            Write(color.R); Write(color.G); Write(color.B); Write(color.A);
        }

        public void Vector(FVector v)
        {
            v.Validate();
            Write(v.X); Write(v.Y); Write(v.Z);
        }

        public void Transform(FTransform transform)
        {
            var q = transform.Rotation;
            q.Validate();
            Write(q.X); Write(q.Y); Write(q.Z); Write(q.W);
            Vector(transform.Translation);
            Vector(transform.Scale3D);
        }
    }
}
