using System.Text;
using System.Text.Json;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace Orbit.Tools;

[UnrealHeaderTool]
public static class OrbitExport
{
    private sealed record Method(string Owner, string Name, string Result, string[] Args);
    private sealed record Event(string Owner, string Name);
    private sealed record Widget(string Name, string Type);

    private static readonly string[] WidgetClasses = ["UButton", "UProgressBar", "UTextBlock"];

    [UhtExporter(Name = "OrbitSurface", ModuleName = "Orbit", Description = "Export Orbit's UMG, actor and component bindings")]
    public static void Export(IUhtExportFactory factory)
    {
        UhtSession session = factory.Session;
        var methods = new List<Method>();
        var events = new List<Event>();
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

        methods.AddRange(ReadFunctions(FindClass(session, "Engine", "AActor"), FunctionType));
        methods.AddRange(ReadFunctions(FindClass(session, "Engine", "USceneComponent"), FunctionType));
        var widgets = ReadWidgets(FindClass(session, "Orbit", "UOrbitPanel")).ToArray();
        if (widgets.Length == 0)
        {
            throw new InvalidOperationException("UOrbitPanel declares no UPROPERTY(meta=(OrbitBind)) fields.");
        }

        var surface = new
        {
            methods = methods.OrderBy(m => m.Owner, StringComparer.Ordinal).ThenBy(m => m.Name, StringComparer.Ordinal),
            events = events.OrderBy(e => e.Owner, StringComparer.Ordinal).ThenBy(e => e.Name, StringComparer.Ordinal),
            widgets
        };
        var options = new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.CamelCase, WriteIndented = true };
        string root = session.ProjectDirectory ?? throw new InvalidOperationException("UHT requires Orbit.uproject.");
        string run = Environment.GetEnvironmentVariable("ORBIT_UHT_RUN") ?? throw new InvalidOperationException("Use Export-Uht.ps1.");
        string output = Path.Combine(root, "Intermediate", "Bindings", $"surface.{Guid.ParseExact(run, "N"):N}.json");
        File.WriteAllText(output, JsonSerializer.Serialize(surface, options) + "\n");
    }

    private static UhtClass FindClass(UhtSession session, string module, string name)
    {
        return session.Modules.Single(m => m.ShortName == module)
            .Headers.SelectMany(h => h.Children).OfType<UhtClass>()
            .SingleOrDefault(c => c.SourceName == name)
            ?? throw new InvalidOperationException($"UHT did not find {module}.{name}.");
    }

    private static IEnumerable<Method> ReadFunctions(UhtClass owner, Func<UhtProperty, string> typeName)
    {
        const EFunctionFlags required = EFunctionFlags.Public | EFunctionFlags.Native;
        const EFunctionFlags excluded = EFunctionFlags.Static | EFunctionFlags.EditorOnly | EFunctionFlags.Delegate;
        foreach (UhtFunction method in owner.Children.OfType<UhtFunction>())
        {
            if (method.DefineScope != UhtDefineScope.None || !method.FunctionFlags.HasFlag(required) ||
                (method.FunctionFlags & excluded) != 0 || method.Deprecated)
            {
                continue;
            }

            string[] args = method.ParameterProperties.ToArray().Cast<UhtProperty>().Select(typeName).ToArray();
            string result = method.ReturnProperty is { } value ? typeName(value) : "void";
            yield return new Method(owner.SourceName, method.SourceName, result, args);
        }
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
        foreach (Method method in ReadFunctions(widget, TypeName))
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
