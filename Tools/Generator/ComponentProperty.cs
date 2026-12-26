using System.Globalization;
using System.Text.RegularExpressions;

namespace Orbit.Generator;

// UHT checks access and reflection flags. Recheck the wire type and the requested set
// before writing any output, including when a previously exported surface is reused.
internal sealed record ComponentProperty(string Owner, string Name, string Type, bool Writable,
    double? Min = null, double? Max = null)
{
    internal string Key => Owner + "." + Name;

    internal static ComponentProperty[] Select(string[]? requested, ComponentProperty[] exported,
        ComponentDefinition[] components)
    {
        var known = components.Select(c => c.Name).ToHashSet(StringComparer.Ordinal);
        var pending = requested?.ToHashSet(StringComparer.Ordinal);
        if (pending?.Count != requested?.Length)
            throw new InvalidDataException("Repeated component property in $properties.");
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var field in exported)
        {
            if (field == null || !known.Contains(field.Owner) || string.IsNullOrEmpty(field.Name) ||
                !Regex.IsMatch(field.Name, @"\A[A-Za-z][A-Za-z0-9_]*\z") || !seen.Add(field.Key) || pending?.Remove(field.Key) == false ||
                field.Type is not ("bool" or "float" or "double" or "int32") ||
                !field.ValidBound(field.Min) || !field.ValidBound(field.Max) || field.Min > field.Max)
            {
                throw new InvalidDataException($"Invalid or unexpected component property {field?.Key}. Run Export-Uht.ps1.");
            }
        }
        if (pending is { Count: > 0 })
            throw new InvalidDataException($"Missing component property {pending.First()}. Run Export-Uht.ps1.");
        return exported.OrderBy(p => p.Key, StringComparer.Ordinal).ToArray();
    }

    private bool ValidBound(double? value) => value == null || Type switch
    {
        "int32" => value is >= int.MinValue and <= int.MaxValue && value == Math.Truncate(value.Value),
        "float" => float.IsFinite((float)value.Value),
        "double" => double.IsFinite(value.Value),
        _ => false
    };

    private string Literal(double value)
    {
        if (Type == "int32") return ((int)value).ToString(CultureInfo.InvariantCulture);
        string text = Type == "float" ? ((float)value).ToString("R", CultureInfo.InvariantCulture) :
            value.ToString("R", CultureInfo.InvariantCulture);
        if (!text.Contains('.') && !text.Contains('E')) text += ".0";
        return Type == "float" ? text + "f" : text;
    }

    private string InvalidValue(bool native)
    {
        if (Type == "bool") return native ? "*Value > 1" : "";
        string value = native ? "*Value" : "value";
        var bounds = new List<string>();
        if (Type is "float" or "double")
            bounds.Add(native ? "!FMath::IsFinite(*Value)" : $"!{Type}.IsFinite(value)");
        if (Min is { } min) bounds.Add($"{value} < {Literal(min)}");
        if (Max is { } max) bounds.Add($"{value} > {Literal(max)}");
        return string.Join(" || ", bounds);
    }

    // One slot per field. Copy values in both directions so bool bitfields never need an address.
    internal WorldBinding Bind(int slot, bool reflected)
    {
        string wire = Type switch { "int32" => "int", "bool" => "byte", _ => Type };
        string native = Type == "bool" ? "uint8" : Type;
        string managed = Type == "bool" ? "bool" : wire;
        string read = reflected ? "Field->GetPropertyValue_InContainer(Target)" : $"Target->{Name}";
        if (Type == "bool") read += " ? 1 : 0";
        string result = Type == "bool" ? "raw != 0" : "raw";
        string call = $"var call = (delegate* unmanaged[Cdecl]<ulong, byte, {wire}*, int>)_world.Function({slot}";
        string body = $"get\n        {{\n            {wire} raw;\n            {call}, recoverySafe: true);\n" +
            $"            Check(call(_key, 0, &raw));\n            return {result};\n        }}";
        string access = "if (!Value) return -2;";
        if (reflected)
        {
            string field = Type switch { "bool" => "FBoolProperty", "float" => "FFloatProperty",
                "double" => "FDoubleProperty", _ => "FIntProperty" };
            string denied = "CPF_Net | CPF_RepNotify | CPF_EditorOnly | CPF_Deprecated" + (Writable ? " | CPF_BlueprintReadOnly" : "");
            access += $"\n    const auto* Field = FindFProperty<{field}>(Owner, TEXT(\"{Name}\"));" +
                "\n    if (!Field || Field->GetOwnerClass() != Owner || Field->ArrayDim != 1 ||" +
                "\n        !Field->HasAllPropertyFlags(CPF_BlueprintVisible | CPF_NativeAccessSpecifierPublic) ||" +
                $"\n        Field->HasAnyPropertyFlags({denied})) return -3;";
        }
        access += $"\n    if (!Write) *Value = {read};";
        if (Writable)
        {
            string check = InvalidValue(native: false);
            string guard = check.Length == 0 ? "" :
                $"if ({check}) throw new ArgumentOutOfRangeException(nameof(value));\n            ";
            string nativeCheck = InvalidValue(native: true);
            if (nativeCheck.Length > 0) access += $"\n    else if ({nativeCheck}) return -2;";
            string value = Type == "bool" ? "*Value != 0" : "*Value";
            access += reflected ? $"\n    else Field->SetPropertyValue_InContainer(Target, {value});" : $"\n    else Target->{Name} = {value};";
            string input = Type == "bool" ? "value ? (byte)1 : (byte)0" : "value";
            body += $"\n        set\n        {{\n            {guard}{wire} raw = {input};\n            {call});\n" +
                "            Check(call(_key, 1, &raw));\n        }";
        }
        else
        {
            access += "\n    else return -3;";
        }
        var code = new ActorEmitter.Conversion($"uint8 Write, {native}* Value", access,
            $"{managed} {DirectEmitter.EscapeName(Name)}", body);
        return new WorldBinding(new Method(Owner, Name, Type, []), Owner, code, this);
    }
}
