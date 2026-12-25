using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp.Syntax;
using Microsoft.CodeAnalysis.Diagnostics;
using System.Collections.Immutable;

namespace Orbit.BehaviorGenerator;

[DiagnosticAnalyzer(LanguageNames.CSharp)]
public sealed class BindingAnalyzer : DiagnosticAnalyzer
{
    private static DiagnosticDescriptor Rule(string id, string title, string message) =>
        new(id, title, message, "Orbit", DiagnosticSeverity.Error, true);

    private static readonly DiagnosticDescriptor Prefix = Rule("ORBIT101", "Invalid Unreal class prefix",
        "The Unreal class '{0}' must start with '{1}' and have a nonempty name");
    private static readonly DiagnosticDescriptor Partial = Rule("ORBIT102", "Live property requires partial",
        "Declare '{0}' as a public partial property on a partial class to use its live Unreal value");
    private static readonly DiagnosticDescriptor Replication = Rule("ORBIT103", "Missing replication declaration",
        "A lifetime condition on '{0}' requires Replicated or ReplicatedUsing");
    private static readonly DiagnosticDescriptor Visibility = Rule("ORBIT104", "Conflicting property flags",
        "'{0}' cannot specify both BlueprintReadWrite and VisibleInstanceOnly");

    public override ImmutableArray<DiagnosticDescriptor> SupportedDiagnostics =>
        [Prefix, Partial, Replication, Visibility];

    public override void Initialize(AnalysisContext context)
    {
        context.ConfigureGeneratedCodeAnalysis(GeneratedCodeAnalysisFlags.None);
        context.EnableConcurrentExecution();
        context.RegisterCompilationStartAction(start =>
        {
            var marker = start.Compilation.GetTypeByMetadataName("Orbit.Contracts.UClassAttribute");
            var property = start.Compilation.GetTypeByMetadataName("Orbit.Contracts.UPropertyAttribute");
            if (marker == null || property == null) return;
            start.RegisterSymbolAction(c =>
            {
                var type = (INamedTypeSymbol)c.Symbol;
                if (!type.GetAttributes().Any(a => SymbolEqualityComparer.Default.Equals(a.AttributeClass, marker))) return;
                for (var root = type.BaseType; root != null; root = root.BaseType)
                {
                    if (root.ContainingAssembly.Name != "Orbit.Bindings" ||
                        root.Name is not ("AActor" or "UObject" or "UActorComponent" or "USceneComponent")) continue;
                    string expected = root.Name[..1];
                    if (type.Name.Length < 2 || !type.Name.StartsWith(expected, StringComparison.Ordinal))
                        c.ReportDiagnostic(Diagnostic.Create(Prefix, type.Locations[0],
                            ImmutableDictionary<string, string?>.Empty.Add("Prefix", expected), type.Name, expected));
                    break;
                }
                foreach (var member in type.GetMembers().OfType<IPropertySymbol>())
                {
                    if (member.PartialDefinitionPart != null) continue;
                    foreach (var attr in member.GetAttributes())
                    {
                        if (!SymbolEqualityComparer.Default.Equals(attr.AttributeClass, property) &&
                            !SymbolEqualityComparer.Default.Equals(attr.AttributeClass?.BaseType, property)) continue;
                        if (attr.ApplicationSyntaxReference?.GetSyntax(c.CancellationToken) is not AttributeSyntax syntax) continue;
                        object? Flag(string name) => attr.NamedArguments.FirstOrDefault(a => a.Key == name).Value.Value;
                        bool replicated = Flag("Replicated") is true || Flag("ReplicatedUsing") is string;
                        bool write = Flag("BlueprintReadWrite") is true;
                        bool visible = Flag("VisibleInstanceOnly") is true;
                        if (!replicated && Flag("Condition") is int and not 0)
                            c.ReportDiagnostic(Diagnostic.Create(Replication, syntax.GetLocation(), member.Name));
                        if (write && visible)
                            c.ReportDiagnostic(Diagnostic.Create(Visibility, syntax.GetLocation(), member.Name));
                        if ((replicated || write || visible) && !member.IsPartialDefinition)
                            c.ReportDiagnostic(Diagnostic.Create(Partial, member.Locations[0], member.Name));
                    }
                }
            }, SymbolKind.NamedType);
        });
    }
}
