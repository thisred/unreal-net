using System.Text.Json;

namespace Orbit.Generator;

internal static class CoverageReport
{
    internal static void Write(string root, string schema, CoverageRow[] rows, List<CoverageRow> proxies)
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
        string html = template.ReadToEnd().ReplaceLineEndings("\n").Replace("<!--ORBIT_COVERAGE-->", json, StringComparison.Ordinal);
        File.WriteAllText(Path.Combine(directory, "index.html"), html);
        Console.WriteLine($"World API: {rows.Length} scanned, {rows.Count(r => r.Status == "required")} required, " +
            $"{rows.Count(r => r.Status == "automatic")} automatic, {rows.Count(r => r.Status == "skipped")} skipped.");
    }
}
