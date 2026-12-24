using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static class PropertyOptions
{
    internal static string Generate(ScriptProperty field)
    {
        var options = field.Metadata;
        string access = options?.VisibleInstanceOnly == true ? "VisibleInstanceOnly, BlueprintReadOnly"
            : field.BlueprintReadWrite ? "EditAnywhere, BlueprintReadWrite" : "EditAnywhere, BlueprintReadOnly";
        if (field.Replicated)
            access += field.ReplicatedUsing is { } notify ? $", ReplicatedUsing = {notify}" : ", Replicated";
        if (options == null) return access;

        var fields = new List<string>();
        Add("ClampMin", options.ClampMin);
        Add("ClampMax", options.ClampMax);
        Add("EditCondition", options.EditCondition);
        Add("ToolTip", options.ToolTip);
        return fields.Count == 0 ? access : $"{access}, meta = ({string.Join(", ", fields)})";

        void Add(string key, string? value)
        {
            if (value != null) fields.Add($"{key} = \"{value}\"");
        }
    }
}
