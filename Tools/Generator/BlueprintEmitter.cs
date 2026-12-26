using System.Text;
using System.Text.Json;
using Orbit.Interop;

namespace Orbit.Generator;

internal static class BlueprintEmitter
{
    private sealed record Asset(string Path, NativeMember[]? Members, string? Kind, NativeParameter[]? Fields, EnumValue[]? Values, string? Layout, bool Managed = false)
    {
        public string Descriptor => Kind + ":" + Path;
    }
    private static string Identifier(string name) => FrameCodec.BlueprintIdentifier(name);

    internal static void Generate(string root, string scan, bool saveSnapshot)
    {
        // Both outputs must describe the same read of the editor's request.
        string input = File.ReadAllText(scan);
        var options = new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase, AllowDuplicateProperties = false };
        var assets = JsonSerializer.Deserialize<Asset[]>(input, options)
            ?? throw new InvalidDataException("Empty Blueprint scan.");
        var model = JsonSerializer.Deserialize<Surface>(File.ReadAllText(Path.Combine(root, "Intermediate/Bindings/surface.json")), options)
            ?? throw new InvalidDataException("Missing UHT surface.");
        var managed = new Dictionary<string, FrameReference>(StringComparer.Ordinal);
        foreach (var asset in assets.Where(a => a.Managed))
        {
            if (asset.Kind is not ("actor" or "object" or "component") || asset.Members == null ||
                !asset.Path.StartsWith("/Script/OrbitBridge.", StringComparison.Ordinal) ||
                !managed.TryAdd(asset.Path, new(asset.Kind, true)))
                throw new InvalidDataException($"Invalid or duplicate managed class in Blueprint scan: {asset.Descriptor}.");
        }
        var known = (model.ValueTypes ?? []).Select(v => v.Descriptor)
            .Concat((model.NativeClasses ?? []).Select(c => (c.Actor ? "actor:" : "object:") + c.Path))
            .Concat(model.Components.Select(c => $"component:/Script/{c.Module ?? "Engine"}.{c.Name[1..]}"))
            .Concat(assets.Where(a => a.Managed || a.Kind is "actor" or "object" && a.Members != null).Select(a => a.Descriptor))
            .ToHashSet(StringComparer.Ordinal);
        FrameReference? ReferenceKind(string path) =>
            managed.TryGetValue(path, out var reference) ? reference :
            known.Contains("actor:" + path) ? new("actor") : known.Contains("object:" + path) ? new("object") :
            known.Contains("component:" + path) ? new("component") : null;

        // Legacy snapshots have no catalog. Once present, never silently drop a
        // managed field, its enclosing record or a method which accepts it.
        if (managed.Count != 0)
        {
            void Validate(string owner, string descriptor)
            {
                foreach (string pin in descriptor.Split('<', '>', ','))
                {
                    int colon = pin.IndexOf(':');
                    if (colon < 0 || pin[..colon] is not ("actor" or "object" or "component" or "class" or "softclass" or "softobject")) continue;
                    string path = pin[(colon + 1)..];
                    if (!path.StartsWith("/Script/OrbitBridge.", StringComparison.Ordinal)) continue;
                    if (!managed.TryGetValue(path, out var reference) ||
                        pin[..colon] is "actor" or "object" or "component" && pin[..colon] != reference.Kind)
                        throw new InvalidDataException($"{owner} references missing or incompatible managed type '{pin}'. Rebuild the editor and rescan.");
                }
            }
            foreach (var asset in assets)
            {
                foreach (var field in asset.Fields ?? []) Validate($"{asset.Path}.{field.Name}", field.Type);
                foreach (var member in asset.Members ?? [])
                {
                    Validate($"{asset.Path}.{member.Name}", member.Type);
                    foreach (var parameter in member.Parameters ?? [])
                        Validate($"{asset.Path}.{member.Name}({parameter.Name})", parameter.Type);
                }
            }
        }

        // A path wrapper must keep its exact class constraint. Never fall back to UObject
        // when the required Blueprint or native proxy is absent from this project.
        bool KnownPin(string pin)
        {
            int colon = pin.IndexOf(':');
            if (colon < 0 || known.Contains(pin)) return true;
            if (pin[..colon] is not ("class" or "softclass" or "softobject")) return false;
            string path = pin[(colon + 1)..];
            return path is "/Script/Engine.Actor" or "/Script/CoreUObject.Object" or
                       "/Script/Engine.ActorComponent" or "/Script/Engine.SceneComponent" ||
                   ReferenceKind(path) != null;
        }
        string? ConvertType(string descriptor)
        {
            // Reflected object pins must name a view present in this particular project's generated assembly.
            if (descriptor.Contains(':') && !descriptor.Split('<', '>', ',').All(KnownPin))
                return null;
            return FrameCodec.FromNative(descriptor, ReferenceKind)?.Type;
        }

        var code = new StringBuilder("#nullable enable\n");
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        int count = 0, skipped = 0;
        var values = assets.Where(a => a.Kind is "enum" or "struct").OrderBy(a => a.Path, StringComparer.Ordinal).ToList();
        // Resolve dependencies in layers. Never emit a partial record that would misalign the packet.
        for (int depth = 0; depth < 16 && values.Count != 0; ++depth)
        {
            var ready = values.Where(a => FrameCodec.FromNative(a.Descriptor) != null &&
                (a.Kind == "enum" ? a.Values is { Length: > 0 } : a.Fields is { Length: > 0 } &&
                    a.Fields.All(f => ConvertType(f.Type) != null && FrameCodec.FromNative(f.Type, ReferenceKind) is { } c &&
                        (c.IsElement || c.Kind == 32)))).ToArray();
            if (ready.Length == 0) break;
            foreach (var item in ready)
            {
                string type = FrameCodec.FromNative(item.Descriptor)!.Type.Replace("@", "");
                if (!names.Add(type)) throw new InvalidDataException($"Ambiguous Blueprint type {item.Path}.");
                var used = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
                    { type[(type.LastIndexOf('.') + 1)..], "value__", "Equals", "GetHashCode", "ToString", "GetType" };
                string Unique(string source)
                {
                    string id = Identifier(source);
                    while (!used.Add(id)) id += "_";
                    return id;
                }
                var fields = item.Fields?.Select(f => f with { Name = Unique(f.Name) }).ToArray();
                var entries = item.Values?.Select(e => e with { Name = Unique(e.Name) }).ToArray();
                ManagedEmitter.EmitNativeValue(code, new(item.Descriptor, fields, entries), ReferenceKind, item.Layout);
                known.Add(item.Descriptor);
                values.Remove(item);
            }
        }
        foreach (var item in values) Console.WriteLine($"Skipped unsupported Blueprint value {item.Path}");
        var classes = assets.Where(a => a.Members != null).OrderBy(a => a.Path, StringComparer.Ordinal).ToArray();
        foreach (var asset in classes)
        {
            string full = (asset.Managed ? FrameCodec.FromNative(asset.Descriptor, ReferenceKind)?.Type.TrimEnd('?') :
                FrameCodec.BlueprintType(asset.Path, true))
                ?? throw new InvalidDataException($"Invalid Blueprint path '{asset.Path}'.");
            int dot = full.LastIndexOf('.');
            string ns = full[8..dot], name = full[(dot + 1)..];
            if (!names.Add(full.Replace("@", ""))) throw new InvalidDataException($"Ambiguous proxy name for {asset.Path}.");
            code.AppendLine($"namespace {ns}\n{{");
            if (asset.Managed || asset.Kind is "actor" or "object")
            {
                string marker = asset.Managed ? ", ManagedView = true" : "";
                code.AppendLine($"[global::Orbit.Bindings.NativeReferenceAttribute({JsonSerializer.Serialize(asset.Descriptor)}{marker})]");
            }
            code.AppendLine($"[global::Orbit.Bindings.BlueprintProxyAttribute({JsonSerializer.Serialize(asset.Path)})]");
            code.AppendLine($"public sealed partial class {name} : global::Orbit.Bindings.BlueprintProxy\n{{");
            var members = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { name, "Target", "OpenMember", "OpenComponent",
                "Dispatch", "MemberCall", "SubscribeEvent", "GetType", "ToString", "Equals", "GetHashCode", "MemberwiseClone",
                "ReferenceEquals", "Finalize" };
            foreach (var member in asset.Members!.OrderBy(m => m.Name, StringComparer.Ordinal))
            {
                string? type = ConvertType(member.Type);
                string? suffix = null;
                if (member.Writable is bool write && type != "void" && member.Parameters == null)
                    suffix = write ? " { get; set; }" : " { get; }";
                else if (member.Parameters is { Length: <= 16 } args)
                {
                    var pins = new List<string>();
                    var used = new HashSet<string>(StringComparer.Ordinal);
                    foreach (var arg in args)
                    {
                        if (ConvertType(arg.Type) is not { } pin || pin == "void" ||
                            arg.Direction is not (null or "ref" or "out")) break;
                        string parameter = Identifier(arg.Name);
                        if (parameter.StartsWith("__", StringComparison.Ordinal)) parameter = "arg" + parameter;
                        while (!used.Add(parameter)) parameter += "_";
                        pins.Add((arg.Direction == null ? "" : arg.Direction + " ") + pin + " @" + parameter);
                    }
                    if (pins.Count == args.Length) suffix = "(" + string.Join(", ", pins) + ");";
                }
                if (type == null || suffix == null || member.Name.Length is 0 or >= 1024 || member.Name.Any(char.IsControl) ||
                    member.Name.Equals("None", StringComparison.OrdinalIgnoreCase))
                {
                    Console.WriteLine($"Skipped unsupported pin or member {asset.Path}.{member.Name}");
                    skipped++;
                    continue;
                }
                string id = Identifier(member.Name);
                while (!members.Add(id)) id += "_";
                code.AppendLine($"    [global::Orbit.Bindings.BlueprintMemberAttribute({JsonSerializer.Serialize(member.Name)})]");
                code.AppendLine($"    public partial {type} @{id}{suffix}");
                count++;
            }
            code.AppendLine("}\n}");
        }
        string output = BlueprintPublisher.Publish(root, input, code.ToString().ReplaceLineEndings("\n"), saveSnapshot);
        Console.WriteLine($"Generated {classes.Length} Blueprint proxies with {count} members ({skipped} unsupported), " +
            $"{assets.Length - classes.Length - values.Count} project value types at {output}.");
    }
}
