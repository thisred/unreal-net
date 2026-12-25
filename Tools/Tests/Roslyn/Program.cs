using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CodeActions;
using Microsoft.CodeAnalysis.CodeFixes;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.Diagnostics;
using Microsoft.CodeAnalysis.Text;
using Orbit.BehaviorGenerator;

if (args.Length != 1) throw new ArgumentException("Pass the prepared project's Intermediate/UnrealNet/References directory.");
using var workspace = new AdhocWorkspace();
var files = ((string)AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES")!).Split(Path.PathSeparator)
    .Concat(new[] { "Orbit.Bindings.dll", "Orbit.Contracts.dll" }.Select(name => Path.Combine(args[0], name)));
var project = workspace.AddProject("Probe", LanguageNames.CSharp)
    .WithCompilationOptions(new CSharpCompilationOptions(OutputKind.DynamicallyLinkedLibrary, allowUnsafe: true))
    .AddMetadataReferences(files.Select(f => MetadataReference.CreateFromFile(f)));
var file = project.AddDocument("ChargeMeter.cs", SourceText.From("""
    using Orbit.Bindings;
    using Orbit.Contracts;
    namespace PowerShiftManaged;
    [UClass]
    public sealed class ChargeMeter : AActor
    {
        [UProperty(0, BlueprintReadWrite = true, VisibleInstanceOnly = true, Condition = LifetimeCondition.OwnerOnly)]
        public int Charge { get; set; }
    }
    """));
var use = file.Project.AddDocument("Use.cs", "namespace PowerShiftManaged; public sealed class Use { public ChargeMeter Value; }");
file = use.Project.GetDocument(file.Id)!;
var analyzer = new BindingAnalyzer();
var provider = new BindingCodeFixes();
async Task<Diagnostic[]> Check(Document doc)
{
    var compilation = (await doc.Project.GetCompilationAsync())!;
    return (await compilation.WithAnalyzers([analyzer]).GetAnalyzerDiagnosticsAsync())
        .OrderBy(d => d.Id).ToArray();
}

var ids = provider.FixableDiagnosticIds.Order().ToArray();
if (!(await Check(file)).Select(d => d.Id).SequenceEqual(ids))
    throw new InvalidDataException(string.Join(Environment.NewLine, (await Check(file)).Select(d => d.ToString())));
foreach (var id in ids)
{
    var diagnostic = (await Check(file)).Single(d => d.Id == id);
    var fixes = new List<CodeAction>();
    await provider.RegisterCodeFixesAsync(new CodeFixContext(file, diagnostic, (action, _) => fixes.Add(action), default));
    var result = (await fixes.Single().GetOperationsAsync(default)).OfType<ApplyChangesOperation>().Single().ChangedSolution;
    file = result.GetDocument(file.Id)!;
    Console.WriteLine($"PASS {id} {fixes.Single().Title}");
}
if ((await Check(file)).Length != 0 ||
    !(await file.Project.GetDocument(use.Id)!.GetTextAsync()).ToString().Contains("AChargeMeter Value"))
    throw new InvalidOperationException("A diagnostic or a stale reference remains.");
var before = (await file.Project.GetCompilationAsync())!;
CSharpGeneratorDriver.Create(new BehaviorGenerator()).RunGeneratorsAndUpdateCompilation(before, out var after, out var diagnostics);
var errors = after.GetDiagnostics().Concat(diagnostics).Where(d => d.Severity == DiagnosticSeverity.Error).ToArray();
if (errors.Length != 0)
    throw new InvalidDataException(string.Join(Environment.NewLine, errors.Select(d => d.ToString())));
Console.WriteLine("PASS generated live binding and cross-document rename using the prepared project.");
