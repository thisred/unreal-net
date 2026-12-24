using System.Globalization;
using System.Reflection;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static class PropertyOptions
{
    private static bool HasLimits(UPropertyAttribute options)
        => !double.IsNaN(options.ClampMin) || !double.IsNaN(options.ClampMax);

    internal static bool HasMetadata(ScriptProperty field)
    {
        var options = field.Property.GetCustomAttribute<UPropertyAttribute>()!;
        return options.VisibleInstanceOnly || HasLimits(options);
    }

    internal static string Generate(ScriptProperty field)
    {
        var options = field.Property.GetCustomAttribute<UPropertyAttribute>()!;
        string access = options.VisibleInstanceOnly ? "VisibleInstanceOnly, BlueprintReadOnly"
            : field.Live ? "EditAnywhere, BlueprintReadWrite" : "EditAnywhere, BlueprintReadOnly";
        if (!HasLimits(options)) return access;

        var member = $"{field.Property.DeclaringType!.Name}.{field.Name}";
        if (options.VisibleInstanceOnly || field.NativeType is not ("float" or "int32") ||
            options.ClampMax < options.ClampMin)
            throw new InvalidDataException($"Invalid editor clamp range on {member}.");
        var fields = new List<string>();
        Add("ClampMin", options.ClampMin);
        Add("ClampMax", options.ClampMax);
        return $"{access}, meta = ({string.Join(", ", fields)})";

        void Add(string key, double value)
        {
            if (double.IsNaN(value)) return;
            if (!float.IsFinite((float)value) || field.NativeType == "int32" && value != (int)value)
                throw new InvalidDataException($"Invalid {key} on {member}.");
            fields.Add($"{key} = \"{value.ToString("R", CultureInfo.InvariantCulture)}\"");
        }
    }
}
