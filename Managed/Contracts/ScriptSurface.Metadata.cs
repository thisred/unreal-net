using System.Globalization;
using System.Text;

namespace Orbit.Contracts;

// Normalized once for the C++ header, the editor manifest and the live DLL's schema check.
internal sealed record ScriptPropertyMetadata(string? Category, string? ToolTip, string? EditCondition,
    string? ClampMin, string? ClampMax, bool VisibleInstanceOnly)
{
    internal void AppendTo(StringBuilder shape)
    {
        // Length prefixes keep category separators and arbitrary tooltip text unambiguous.
        Add("category", Category);
        Add("toolTip", ToolTip);
        Add("editCondition", EditCondition);
        Add("clampMin", ClampMin);
        Add("clampMax", ClampMax);
        if (VisibleInstanceOnly) shape.Append("|visibleInstanceOnly");

        void Add(string key, string? value)
        {
            if (value != null)
                shape.Append('|').Append(key).Append(':').Append(value.Length.ToString(CultureInfo.InvariantCulture))
                    .Append(':').Append(value);
        }
    }
}

internal sealed partial class ScriptSurface
{
    private void ApplyMetadata(List<(int Slot, UPropertyAttribute Options)> metadata)
    {
        Dictionary<string, ScriptProperty>? fields = null;
        var dependencies = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var (slot, options) in metadata)
        {
            var field = Properties[slot];
            var member = $"{field.Property.DeclaringType!.Name}.{field.Property.Name}";
            ValidateText(options.Category, nameof(options.Category), member);
            ValidateText(options.ToolTip, nameof(options.ToolTip), member);
            if (options.Category?.Split('|').Any(part => part.Length == 0 || part != part.Trim()) == true)
                throw new InvalidDataException($"Invalid Category segment on {member}.");

            string? condition = null;
            if (options.EditCondition is { } expression)
            {
                fields ??= Properties.ToDictionary(p => p.Property.Name, StringComparer.Ordinal);
                bool negate = expression.StartsWith('!');
                string name = negate ? expression[1..] : expression;
                if (options.VisibleInstanceOnly || !fields.TryGetValue(name, out var target) ||
                    target.NativeType != "bool" || field.Name == target.Name)
                    throw new InvalidDataException($"EditCondition requires another reflected bool property and an editable field on {member}.");
                condition = negate ? "!" + target.Name : target.Name;
                if (condition.Length >= 1024)
                    throw new InvalidDataException($"EditCondition is too long on {member}.");
                dependencies.Add(field.Property.Name, target.Property.Name);
            }

            if (options.ClampMax < options.ClampMin)
                throw new InvalidDataException($"Invalid editor clamp range on {member}.");
            string? Limit(string key, double value)
            {
                if (double.IsNaN(value)) return null;
                if (options.VisibleInstanceOnly || field.NativeType is not ("float" or "double" or "int32") ||
                    !double.IsFinite(value) || field.NativeType == "float" && !float.IsFinite((float)value) ||
                    field.NativeType == "int32" && value != (int)value)
                    throw new InvalidDataException($"Invalid {key} on {member}.");
                return value.ToString("R", CultureInfo.InvariantCulture);
            }
            Properties[slot] = field with
            {
                Metadata = new(options.Category, options.ToolTip, condition, Limit("ClampMin", options.ClampMin),
                    Limit("ClampMax", options.ClampMax), options.VisibleInstanceOnly)
            };
        }

        // Inherited properties cannot depend on a descendant. Only this class can introduce a new cycle.
        if (dependencies.Count == 0) return;
        var visited = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var start in dependencies.Keys)
        {
            var current = start;
            while (dependencies.TryGetValue(current, out var next))
            {
                if (!visited.TryAdd(current, start))
                {
                    if (visited[current] == start)
                        throw new InvalidDataException($"EditCondition cycle at {fields![current].Property.DeclaringType!.Name}.{current}.");
                    break;
                }
                current = next;
            }
        }
    }

    private static void ValidateText(string? value, string key, string member)
    {
        if (value == null) return;
        // Both strings are inserted into a quoted UHT specifier without an escape pass.
        if (value.Length is 0 or >= 1024 || value != value.Trim() ||
            value.Any(c => char.IsControl(c) || c is '"' or '\\' or '\u2028' or '\u2029'))
            throw new InvalidDataException($"Invalid {key} on {member}. Use single-line text without quotes or backslashes.");
    }
}
