using System.Text.Json;

namespace Orbit.Generator;

internal sealed record Declaration(string Module, string Owner, string Name, string Kind, string Signature, string Reason,
    string? RuntimeExclusion = null);
internal sealed record ExcludedModule(string Name, string Reason);
internal sealed record ApiInventory(Declaration[] Entries, ExcludedModule[] ExcludedModules);

internal static class CoverageReport
{
    internal static void Write(string root, string schema, CoverageRow[] rows, List<CoverageRow> proxies, Surface model)
    {
        string directory = Path.Combine(root, "out", "Bindings");
        Directory.CreateDirectory(directory);
        object report = new { schema, methods = rows };
        if (proxies.Count != 0)
        {
            var modules = proxies.GroupBy(row => row.Module).OrderBy(g => g.Key, StringComparer.Ordinal).Select(g => new
            {
                name = g.Key,
                classes = g.Select(row => row.Owner).Distinct(StringComparer.Ordinal).Count(),
                methods = g.Count(row => row.Signature.Contains('(')),
                properties = g.Count(row => row.Reason != "BlueprintAssignable" && !row.Signature.Contains('(')),
                events = g.Count(row => row.Reason == "BlueprintAssignable")
            }).ToArray();
            report = new { schema, methods = rows.Concat(proxies), modules };
            Console.WriteLine($"Native proxies: {modules.Length} modules, {modules.Sum(m => m.classes)} classes, " +
                $"{modules.Sum(m => m.methods)} methods, {modules.Sum(m => m.properties)} properties, {modules.Sum(m => m.events)} events.");
        }
        string json = JsonSerializer.Serialize(report, new JsonSerializerOptions
        {
            PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
            WriteIndented = true
        });
        File.WriteAllText(Path.Combine(directory, "coverage.json"), json + "\n");
        using var template = new StreamReader(typeof(CoverageReport).Assembly.GetManifestResourceStream("Orbit.CoverageReport.html")
            ?? throw new InvalidDataException("Missing Orbit coverage report template."));
        string page = template.ReadToEnd().ReplaceLineEndings("\n");
        string html = page.Replace("<!--ORBIT_COVERAGE-->", json, StringComparison.Ordinal);
        if (model.Inventory != null)
        {
            WriteInventory(directory, schema, page, rows.Concat(proxies), model, model.Inventory);
            html = html.Replace("<!--INVENTORY-->", "<a href=\"inventory.html\">查看全部 UHT 声明 ↗</a>", StringComparison.Ordinal);
        }
        File.WriteAllText(Path.Combine(directory, "index.html"), html);
        Console.WriteLine($"World API: {rows.Length} scanned, {rows.Count(r => r.Status == "required")} required, " +
            $"{rows.Count(r => r.Status == "automatic")} automatic, {rows.Count(r => r.Status == "skipped")} skipped.");
    }

    private sealed record Entry(string Module, string Owner, string Name, string Kind, string Signature,
        string Status, string Reason, string? Proxy, string? Declaration, int? Slot, string? Hook, bool? PublicRuntime, string? RuntimeExclusion);

    private static void WriteInventory(string directory, string schema, string template, IEnumerable<CoverageRow> calls,
        Surface model, ApiInventory inventory)
    {
        // One declaration has one identity, even when it has both direct and reflected adapters.
        var bindings = calls.GroupBy(c => (c.Module, c.Owner, c.Name))
            .ToDictionary(g => g.Key, g => g.OrderBy(c => c.Status switch { "required" => 0, "automatic" => 1, _ => 2 }).First());
        var candidates = (model.NativeClasses ?? []).SelectMany(c => c.Members.Select(m => (c.Module, c.Name, m.Name))).ToHashSet();
        var overrides = (model.NativeHooks ?? []).ToDictionary(h => (h.Module, h.Owner, h.Function.Name));
        var classes = new Dictionary<(string, string), List<string>>();
        void Register(string module, string name, string path)
        {
            if (!classes.TryGetValue((module, name), out var paths)) classes.Add((module, name), paths = []);
            paths.Add(path);
        }
        foreach (var c in model.Components) Register(c.Module ?? "Engine", c.Name, $"Orbit.Bindings.{c.Name}");
        foreach (var c in model.NativeClasses ?? []) Register(c.Module, c.Name, $"Orbit.Bindings.Native.{c.Module}.{c.Name}Proxy");
        foreach (var c in model.NativeBases ?? []) Register(c.Module, c.Name, $"Orbit.Bindings.Native.{c.Module}.Bases.{c.Name}");
        foreach (var c in model.Libraries ?? []) Register(c.Module, c.Name, $"Orbit.Bindings.Native.{c.Module}.{c.Name}");
        foreach (var c in bindings.Values.Where(c => c.Status != "skipped" && c.Proxy != null))
            if (!classes.ContainsKey((c.Module, c.Owner))) Register(c.Module, c.Owner, c.Proxy!);
        var values = (model.ValueTypes ?? []).ToDictionary(v => v.Descriptor,
            v => Interop.FrameCodec.FromNative(v.Descriptor)!.Type.Replace("global::", ""));
        foreach (string math in new[] { "Vector", "Vector2D", "Vector4", "Quat", "Rotator", "Transform", "LinearColor" })
            values.TryAdd("struct:/Script/CoreUObject." + math, "Orbit.Bindings.F" + math);
        values.TryAdd("struct:/Script/GameplayTags.GameplayTag", "Orbit.Bindings.FGameplayTag");
        values.TryAdd("struct:/Script/GameplayTags.GameplayTagContainer", "Orbit.Bindings.FGameplayTagContainer");
        values.TryAdd("struct:/Script/CoreUObject.PrimaryAssetType", "Orbit.Bindings.FPrimaryAssetType");
        values.TryAdd("struct:/Script/CoreUObject.InstancedStruct", "Orbit.Bindings.FInstancedStruct");
        values.TryAdd("struct:/Script/CoreUObject.PrimaryAssetId", "Orbit.Bindings.FPrimaryAssetId");

        Entry Resolve(Declaration d)
        {
            var key = (d.Module, d.Owner, d.Name);
            string? type = null;
            if (d.Kind == "class" && classes.TryGetValue((d.Module, d.Owner), out var paths))
                type = string.Join(" / ", paths.Distinct());
            if (d.Kind is "struct" or "enum")
                values.TryGetValue($"{d.Kind}:/Script/{d.Module}.{d.Name}", out type);
            bool member = d.Kind is "method" or "property" or "event";
            var binding = member ? bindings.GetValueOrDefault(key) : null;
            var hook = d.Kind == "method" ? overrides.GetValueOrDefault(key) : null;
            string? callback = hook == null ? null : $"Override_{d.Name}";
            string status = type != null ? "automatic" : binding is { Status: not "skipped" } ? binding.Status :
                hook != null ? "override" : "skipped";
            string reason = type != null ? "" : status == "override" ? hook!.Kind :
                binding?.Reason is { Length: > 0 } why ? why : status == "skipped" ? d.Reason : "";
            if (status == "skipped" && binding == null && candidates.Contains(key))
                reason = "与代理保留名称或继承成员冲突 · " + d.Name;
            if (status == "skipped" && string.IsNullOrWhiteSpace(reason))
                throw new InvalidDataException($"Missing filter reason for {key}.");
            return new(d.Module, d.Owner, d.Name, d.Kind, d.Signature, status, reason, binding?.Proxy,
                type ?? binding?.Declaration ?? callback, binding?.Slot, callback, member ? d.RuntimeExclusion == null : null, d.RuntimeExclusion);
        }
        var entries = inventory.Entries.Select(Resolve).ToArray();
        static object Count(IEnumerable<Entry> source)
        {
            int total = 0, exposed = 0, callbacks = 0, skipped = 0;
            foreach (var entry in source)
            {
                total++;
                if (entry.Status == "override") callbacks++;
                else if (entry.Status == "skipped") skipped++;
                else exposed++;
            }
            return new { total, exposed, overridesOnly = callbacks, skipped,
                percent = total == 0 ? 0 : Math.Round(100.0 * exposed / total, 2) };
        }
        var members = entries.Where(e => e.Kind is "method" or "property" or "event").ToArray();
        var runtime = members.Where(e => e.PublicRuntime == true).ToArray();
        var report = new
        {
            schema, scope = "UHT runtime modules, declared classes, structs, enums and class members",
            members = Count(members), kinds = entries.GroupBy(e => e.Kind).Select(g => new { kind = g.Key, counts = Count(g) }),
            publicRuntime = Count(runtime),
            publicKinds = runtime.GroupBy(e => e.Kind).Select(g => new { kind = g.Key, counts = Count(g) }),
            runtimeExclusions = members.Where(e => e.RuntimeExclusion != null).GroupBy(e => e.RuntimeExclusion)
                .OrderByDescending(g => g.Count()).ThenBy(g => g.Key, StringComparer.Ordinal)
                .Select(g => new { reason = g.Key, count = g.Count() }),
            runtimeGaps = runtime.Where(e => e.Status == "skipped").GroupBy(e => e.Reason.Split(" · ")[0])
                .OrderByDescending(g => g.Count()).ThenBy(g => g.Key, StringComparer.Ordinal)
                .Select(g => new { reason = g.Key, count = g.Count() }),
            modules = members.GroupBy(e => e.Module).Select(g => new { name = g.Key, counts = Count(g),
                publicRuntime = Count(g.Where(e => e.PublicRuntime == true)) }),
            inventory.ExcludedModules, methods = entries
        };
        var json = JsonSerializer.Serialize(report, new JsonSerializerOptions
        {
            PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
            DefaultIgnoreCondition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull
        });
        File.WriteAllText(Path.Combine(directory, "inventory.json"), json + "\n");
        string html = template.Replace("World API 绑定报告", "UHT 声明覆盖率", StringComparison.Ordinal)
            .Replace("coverage.json", "inventory.json", StringComparison.Ordinal)
            .Replace("<!--INVENTORY-->", "<a href=\"index.html\">查看调用接口 ↗</a>", StringComparison.Ordinal)
            .Replace("<!--ORBIT_COVERAGE-->", json, StringComparison.Ordinal);
        File.WriteAllText(Path.Combine(directory, "inventory.html"), html);
        Console.WriteLine($"UHT inventory: {entries.Length} declarations, {members.Length} class members, {runtime.Length} public runtime members.");
    }
}
