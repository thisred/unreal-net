using System.Text.Json;

namespace Orbit.Generator;

internal static class CoverageReport
{
    internal static void Write(string root, string schema, CoverageRow[] rows)
    {
        string directory = Path.Combine(root, "out", "Bindings");
        Directory.CreateDirectory(directory);
        string json = JsonSerializer.Serialize(new { schema, methods = rows }, new JsonSerializerOptions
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
