using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace Orbit.Tools;

[UnrealHeaderTool]
public static class OrbitExport
{
    private sealed record Method(string Owner, string Name, string Result, string[] Args,
        string[]? ParameterNames = null, bool? BlueprintCallable = null, bool? InternalOnly = null,
        bool? Deprecated = null, bool? Networked = null, bool? Exposed = null);
    private sealed record Event(string Owner, string Name);
    private sealed record Widget(string Name, string Type);
    private sealed record EnumValue(string Name, int Value);
    private sealed record EnumDefinition(string Type, EnumValue[] Values);
    private sealed record Component(string Name, string Parent);

    private static readonly string[] WidgetClasses = ["UButton", "UProgressBar", "UTextBlock"];
    private static readonly string[] WorldClasses =
    [
        "AActor", "UActorComponent", "USceneComponent", "UPrimitiveComponent", "UBoxComponent", "UCameraComponent",
        "UStaticMeshComponent", "UPhysicsHandleComponent", "UMaterialInstanceDynamic"
    ];
    private static readonly string[] ComponentLeaves =
        ["UStaticMeshComponent", "UChildActorComponent", "UCameraComponent", "UBoxComponent", "UPhysicsHandleComponent"];

    [UhtExporter(Name = "OrbitSurface", ModuleName = "OrbitBridge", Description = "Export world bindings, component hierarchy and optional UMG bindings")]
    public static void Export(IUhtExportFactory factory)
    {
        UhtSession session = factory.Session;
        bool standalone = Environment.GetEnvironmentVariable("ORBIT_UHT_STANDALONE") == "1";
        var methods = new List<Method>();
        var events = new List<Event>();
        Widget[] widgets = standalone ? [] : ReadPanel(session, methods, events);

        var enums = new HashSet<UhtEnum>();
        foreach (string owner in WorldClasses)
        {
            methods.AddRange(ReadFunctions(FindClass(session, "Engine", owner), enums));
        }

        var surface = new
        {
            methods = methods.OrderBy(m => m.Owner, StringComparer.Ordinal).ThenBy(m => m.Name, StringComparer.Ordinal),
            events = events.OrderBy(e => e.Owner, StringComparer.Ordinal).ThenBy(e => e.Name, StringComparer.Ordinal),
            widgets,
            enums = ReadEnums(enums),
            components = ReadComponents(session)
        };
        var options = new JsonSerializerOptions
        {
            PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
            DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
            WriteIndented = true
        };
        string root = session.ProjectDirectory ?? throw new InvalidOperationException("UHT requires a .uproject file.");
        string run = Environment.GetEnvironmentVariable("ORBIT_UHT_RUN") ?? throw new InvalidOperationException("Use Export-Uht.ps1.");
        string output = Path.Combine(root, "Intermediate", "Bindings", $"surface.{Guid.ParseExact(run, "N"):N}.json");
        File.WriteAllText(output, JsonSerializer.Serialize(surface, options) + "\n");
    }

    private static Widget[] ReadPanel(UhtSession session, List<Method> methods, List<Event> events)
    {
        foreach (string owner in WidgetClasses.Append("UWidget"))
        {
            UhtClass widget = FindClass(session, "UMG", owner);
            methods.AddRange(ReadMethods(widget));
            foreach (UhtMulticastDelegateProperty signal in widget.Children.OfType<UhtMulticastDelegateProperty>())
            {
                if (signal.DefineScope == UhtDefineScope.None && signal.Function.Children.Count == 0 &&
                    signal.PropertyFlags.HasFlag(EPropertyFlags.BlueprintAssignable) &&
                    signal.PropertyExportFlags.HasFlag(UhtPropertyExportFlags.Public))
                {
                    events.Add(new Event(owner, signal.SourceName));
                }
            }
        }

        var widgets = ReadWidgets(FindClass(session, "Orbit", "UOrbitPanel")).ToArray();
        if (widgets.Length == 0)
        {
            throw new InvalidOperationException("UOrbitPanel declares no UPROPERTY(meta=(OrbitBind)) fields.");
        }

        return widgets;
    }

    private static UhtClass FindClass(UhtSession session, string module, string name)
    {
        return session.Modules.Single(m => m.ShortName == module)
            .Headers.SelectMany(h => h.Children).OfType<UhtClass>()
            .SingleOrDefault(c => c.SourceName == name)
            ?? throw new InvalidOperationException($"UHT did not find {module}.{name}.");
    }

    private static IEnumerable<Component> ReadComponents(UhtSession session)
    {
        var root = FindClass(session, "Engine", "UActorComponent");
        var script = FindClass(session, "OrbitBridge", "UOrbitScriptComponent");
        var generated = script.HeaderFile.Module.Headers
            .Where(h => h.FileNameWithoutExtension == "OrbitScriptTypes")
            .SelectMany(h => h.Children).OfType<UhtClass>().Where(c => c.IsChildOf(script));
        var depths = new Dictionary<UhtClass, int>();
        foreach (var type in ComponentLeaves.Select(name => FindClass(session, "Engine", name)).Append(script).Concat(generated))
        {
            Include(type);
        }
        return depths.OrderBy(p => p.Value).ThenBy(p => p.Key.SourceName, StringComparer.Ordinal)
            .Select(p => new Component(p.Key.SourceName, p.Key.SuperClass!.SourceName));

        int Include(UhtClass type)
        {
            if (depths.TryGetValue(type, out int depth))
            {
                return depth;
            }
            if (type.SuperClass == null || type.DefineScope != UhtDefineScope.None)
            {
                throw new InvalidOperationException($"Expected a runtime UActorComponent subclass, found {type.SourceName}.");
            }
            depth = type == root ? 0 : Include(type.SuperClass) + 1;
            depths.Add(type, depth);
            return depth;
        }
    }

    private static IEnumerable<EnumDefinition> ReadEnums(IEnumerable<UhtEnum> enums)
    {
        foreach (var type in enums.OrderBy(e => e.FullyQualifiedCppType, StringComparer.Ordinal))
        {
            // UHT uses -1 for expressions it cannot resolve. Flags need a separate mask contract.
            if (type.EnumFlags.HasFlag(EEnumFlags.Flags) || type.MetaData.ContainsKey("Bitflags") ||
                type.EnumValues.Any(v => v.Value is < 0 or > int.MaxValue))
            {
                continue;
            }

            var values = new List<EnumValue>();
            var seen = new HashSet<int>();
            for (int i = 0; i < type.EnumValues.Count; i++)
            {
                var entry = type.EnumValues[i];
                string name = type.GetShortEnumName(entry.Name);
                if (type.MetaData.ContainsKey("Hidden", i) || type.MetaData.ContainsKey("Deprecated", i) ||
                    name.Equals("MAX", StringComparison.OrdinalIgnoreCase) || name.EndsWith("_MAX", StringComparison.OrdinalIgnoreCase) ||
                    name.EndsWith("_DEPRECATED", StringComparison.OrdinalIgnoreCase) || !seen.Add((int)entry.Value))
                {
                    continue;
                }
                values.Add(new EnumValue(name, (int)entry.Value));
            }
            if (values.Count != 0)
            {
                yield return new EnumDefinition(type.FullyQualifiedCppType, values.ToArray());
            }
        }
    }

    private static IEnumerable<Method> ReadFunctions(UhtClass owner, HashSet<UhtEnum>? enums = null)
    {
        const EFunctionFlags required = EFunctionFlags.Public | EFunctionFlags.Native;
        const EFunctionFlags excluded = EFunctionFlags.Static | EFunctionFlags.EditorOnly | EFunctionFlags.Delegate;
        var inline = enums != null ? InlineDefinitions(owner) : null;
        Func<UhtProperty, string> typeName = enums != null ? FunctionType : TypeName;
        foreach (UhtFunction method in owner.Children.OfType<UhtFunction>())
        {
            if (method.DefineScope != UhtDefineScope.None || !method.FunctionFlags.HasFlag(required) ||
                (method.FunctionFlags & excluded) != 0 || method.Deprecated)
            {
                continue;
            }

            var parameters = method.ParameterProperties.ToArray();
            string[] args = parameters.Cast<UhtProperty>().Select(typeName).ToArray();
            string result = method.ReturnProperty is { } value ? typeName(value) : "void";
            if (enums == null)
            {
                yield return new Method(owner.SourceName, method.SourceName, result, args);
                continue;
            }

            foreach (var property in parameters.Append(method.ReturnProperty))
            {
                UhtEnum? type = property switch
                {
                    UhtEnumProperty e => e.Enum,
                    UhtByteProperty b => b.Enum,
                    _ => null
                };
                if (type != null)
                {
                    enums.Add(type);
                }
            }
            var flags = method.FunctionFlags;
            bool exposed = owner.ClassFlags.HasFlag(EClassFlags.RequiredAPI) || flags.HasFlag(EFunctionFlags.RequiredAPI) ||
                inline!.Contains(method) || args.Length == 0 && HasInlineGetter(owner, method);
            yield return new Method(owner.SourceName, method.SourceName, result, args,
                parameters.Select(p => p.SourceName).ToArray(), flags.HasFlag(EFunctionFlags.BlueprintCallable),
                IsMarked(method, "BlueprintInternalUseOnly") || IsMarked(method, "BlueprintProtected") ||
                    method.MetaData.GetValueOrDefault("Category").Equals("Editor", StringComparison.OrdinalIgnoreCase),
                IsMarked(method, "DeprecatedFunction") ||
                    method.MetaData.GetValueOrDefault("DisplayName").Contains("(Deprecated)", StringComparison.OrdinalIgnoreCase),
                flags.HasFlag(EFunctionFlags.Net), exposed);
        }
    }

    private static bool IsMarked(UhtFunction method, string key)
    {
        return method.MetaData.TryGetValue(key, out string? value) &&
            (string.IsNullOrEmpty(value) || method.MetaData.GetBoolean(key));
    }

    private static HashSet<UhtFunction> InlineDefinitions(UhtClass owner)
    {
        var functions = new HashSet<UhtFunction>();
        foreach (var declaration in owner.Declarations ?? [])
        {
            // UE 5.7 records the declaration including a terminal ';' but skips the body of in-class definitions.
            if (declaration.Function is { } method && declaration.Tokens.Length > 0 &&
                owner.HeaderFile.Data.Span[declaration.Tokens[^1].InputEndPos..].TrimStart().StartsWith("{"))
            {
                functions.Add(method);
            }
        }
        return functions;
    }

    // UHT does not mark out-of-class inline definitions as RequiredAPI. Match only the exact nullary getter.
    private static bool HasInlineGetter(UhtClass owner, UhtFunction method)
    {
        // Legacy enum returns use TEnumAsByte in the thunk and the enum name in the C++ signature.
        string nativeResult = method.ReturnProperty?.AppendText(new StringBuilder(), UhtPropertyTextType.ClassFunctionArgOrRetVal).ToString() ?? "void";
        string signature = Regex.Escape($"{nativeResult} {owner.SourceName}::{method.SourceName}");
        string pattern = $@"(?m)^[\t ]*(?:inline|FORCEINLINE)[\t ]+{signature}\(\)\s*(?:const\s*)?\{{";
        return Regex.IsMatch(owner.HeaderFile.Data.Span, pattern, RegexOptions.CultureInvariant, TimeSpan.FromSeconds(1));
    }

    private static string FunctionType(UhtProperty property)
    {
        var text = new StringBuilder();
        var flags = property.PropertyFlags;
        // UHT marks returns as OutParm as well, even for values returned by copy.
        if (flags.HasFlag(EPropertyFlags.ReturnParm))
        {
            return property.AppendText(text, UhtPropertyTextType.FunctionThunkRetVal).ToString();
        }
        if (flags.HasFlag(EPropertyFlags.OutParm) && !flags.HasFlag(EPropertyFlags.ConstParm))
        {
            text.Append(flags.HasFlag(EPropertyFlags.ReferenceParm) ? "ref " : "out ");
        }
        property.AppendFullDecl(text, UhtPropertyTextType.ClassFunctionArgOrRetVal, skipParameterName: true);
        return text.ToString().TrimEnd();
    }

    private static IEnumerable<Method> ReadMethods(UhtClass widget)
    {
        var emitted = new HashSet<string>(StringComparer.Ordinal);
        foreach (Method method in ReadFunctions(widget))
        {
            emitted.Add(method.Name);
            yield return method;
        }

        // UHT resolves native accessors such as UProgressBar::GetPercent even without UFUNCTION.
        foreach (UhtProperty field in widget.Children.OfType<UhtProperty>())
        {
            if (field.DefineScope != UhtDefineScope.None || !field.HasGetterOrSetter)
            {
                continue;
            }

            if (field.Getter is { } getter && field.PropertyExportFlags.HasFlag(UhtPropertyExportFlags.GetterFound)
                && emitted.Add(getter))
            {
                yield return new Method(widget.SourceName, getter, TypeName(field), []);
            }
            if (field.Setter is { } setter && field.PropertyExportFlags.HasFlag(UhtPropertyExportFlags.SetterFound)
                && emitted.Add(setter))
            {
                yield return new Method(widget.SourceName, setter, "void", [TypeName(field)]);
            }
        }
    }

    private static string TypeName(UhtProperty property)
    {
        return property is UhtBoolProperty ? "bool" : property.GetUserFacingDecl();
    }

    private static IEnumerable<Widget> ReadWidgets(UhtClass panel)
    {
        foreach (UhtProperty field in panel.Children.OfType<UhtProperty>())
        {
            if (!field.MetaData.ContainsKey("OrbitBind"))
            {
                continue;
            }

            if (field is not UhtObjectProperty { CppForm: UhtObjectCppForm.TObjectPtrObject } reference ||
                !WidgetClasses.Contains(reference.Class.SourceName) || field.DefineScope != UhtDefineScope.None ||
                field.ArrayDimensions != null)
            {
                throw new InvalidOperationException($"{panel.SourceName}.{field.SourceName} must be a single " +
                    $"runtime TObjectPtr<T> with T in [{string.Join(", ", WidgetClasses)}].");
            }

            yield return new Widget(field.SourceName, reference.Class.SourceName);
        }
    }
}
