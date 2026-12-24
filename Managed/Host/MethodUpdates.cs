using System.IO.Compression;
using System.Reflection;
using System.Reflection.Metadata;
using System.Reflection.PortableExecutable;
using System.Runtime.Loader;
using System.Text;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;
using Microsoft.CodeAnalysis.Emit;
using Microsoft.CodeAnalysis.Text;

namespace Orbit.Host;

// Only the source comparison can request a full build. No compiler, loader or
// ApplyUpdate failure is a reason to retry a live edit by replacing a DLL.
internal sealed class MethodBuildRequiredException(string message) : InvalidOperationException(message);

// One batch per active game module. Neither the worker nor its pending result owns a
// live assembly or UE object. Replacing the module discards even an unfinished edit.
internal sealed class MethodUpdates
{
    private sealed record Delta(string Name, Guid ModuleId, Action<Assembly> Apply);

    private readonly MethodCompiler[] _compilers;
    private Task<Delta?>? _pending;

    internal MethodUpdates(byte[] image) => _compilers = [new MethodCompiler(image)];

    internal MethodUpdates(IReadOnlyDictionary<string, byte[]> images) =>
        _compilers = images.Select(pair => new MethodCompiler(pair.Value, images)).ToArray();

    // The editor starts once (0), then polls (1) on the game thread. Return 1 while
    // compiling, 2 for no changes and 0 only after the runtime accepted the delta.
    internal int Update(Assembly game, int slot, IReadOnlyDictionary<string, Assembly>? libraries = null)
    {
        if (slot == 0 && _pending == null)
        {
            if (!MetadataUpdater.IsSupported)
                throw new InvalidOperationException("CoreCLR method updates unavailable. Restart the editor after prepare.");
            _pending = Task.Run(Compile);
            return 1;
        }
        if (slot != 1 || _pending == null)
            throw new InvalidOperationException("No matching method update for this game module.");
        if (!_pending.IsCompleted) return 1;
        var task = _pending;
        _pending = null;
        Delta? delta;
        try
        {
            delta = task.GetAwaiter().GetResult();
        }
        catch (MethodBuildRequiredException) when (game.ManifestModule.ModuleVersionId != _compilers[0].ModuleId)
        {
            throw new InvalidOperationException($"The loaded module no longer matches {_compilers[0].Name}. Restart PIE.");
        }
        if (delta == null) return 2;
        var target = game.GetName().Name == delta.Name ? game : libraries?.GetValueOrDefault(delta.Name);
        if (target == null || target.GetName().Name != delta.Name || target.ManifestModule.ModuleVersionId != delta.ModuleId ||
            AssemblyLoadContext.GetLoadContext(target) != AssemblyLoadContext.GetLoadContext(game))
            throw new InvalidOperationException($"The loaded module no longer matches {delta.Name}. Restart PIE.");
        delta.Apply(target);
        return 0;
    }

    private Delta? Compile()
    {
        Delta? delta = null;
        foreach (var compiler in _compilers)
        {
            var apply = compiler.Compile();
            if (apply == null) continue;
            // CoreCLR cannot roll back an accepted delta. Validate the entire batch first.
            if (delta != null)
                throw new InvalidOperationException($"Changes span {delta.Name} and {compiler.Name}. " +
                    "Apply one assembly at a time or stop PIE and compile C#. Nothing was applied.");
            delta = new Delta(compiler.Name, compiler.ModuleId, apply);
        }
        return delta;
    }
}

internal sealed class MethodCompiler(byte[] image, IReadOnlyDictionary<string, byte[]>? images = null)
{
    internal string Name { get; private set; } = null!;
    internal Guid ModuleId { get; private set; }
    private CSharpCompilation _current = null!;
    private EmitBaseline? _baseline;
    private string _project = null!;
    private string _projectText = null!;
    private readonly HashSet<string> _files = new(StringComparer.OrdinalIgnoreCase);

    // A gameplay package and its private libraries cannot be replaced during PIE.
    private InvalidOperationException NeedsBuild(string reason) => images == null
        ? new MethodBuildRequiredException($"{reason} Use DLL replacement or stop PIE and compile C#.")
        : new InvalidOperationException($"{reason} Stop PIE and compile C# for this gameplay package.");

    internal Action<Assembly>? Compile()
    {
        if (_baseline == null) Initialize();
        string folder = Path.GetDirectoryName(_project)!;
        if (File.ReadAllText(_project) != _projectText)
            throw NeedsBuild($"Project changed: {Path.GetFileName(_project)}.");
        var added = Directory.EnumerateFiles(folder, "*.cs", SearchOption.AllDirectories).FirstOrDefault(p =>
            !Path.GetRelativePath(folder, p).Split(Path.DirectorySeparatorChar).Any(s => s is "bin" or "obj") &&
            !_files.Contains(p));
        if (added != null)
            throw NeedsBuild($"Source added: {Path.GetRelativePath(folder, added)}.");

        var next = _current;
        var changes = new List<(MethodDeclarationSyntax Old, MethodDeclarationSyntax New)>();
        foreach (var tree in _current.SyntaxTrees)
        {
            if (!_files.Contains(tree.FilePath)) continue;
            if (!File.Exists(tree.FilePath))
                throw NeedsBuild($"Source removed: {Path.GetRelativePath(folder, tree.FilePath)}.");
            var text = SourceText.From(File.ReadAllText(tree.FilePath), Encoding.UTF8);
            if (tree.GetText().ContentEquals(text)) continue;
            var edited = tree.WithChangedText(text);
            Check(edited.GetDiagnostics());
            Compare(tree, edited, changes);
            next = next.ReplaceSyntaxTree(tree, edited);
        }
        if (changes.Count == 0) return null;
        foreach (var tree in changes.Select(pair => pair.New.SyntaxTree).Distinct())
            Check(next.GetSemanticModel(tree).GetDiagnostics());

        // Diagnose invalid method bodies before deciding how to apply a valid edit.
        foreach (var (oldMethod, newMethod) in changes)
        {
            if (oldMethod.Modifiers.Any(SyntaxKind.AsyncKeyword) ||
                oldMethod.DescendantNodes().Concat(newMethod.DescendantNodes()).Any(n => n is
                    YieldStatementSyntax or AnonymousFunctionExpressionSyntax or QueryExpressionSyntax ||
                    n is LocalFunctionStatementSyntax local && local.Modifiers.Any(SyntaxKind.AsyncKeyword)))
                throw NeedsBuild($"{Path.GetFileName(newMethod.SyntaxTree.FilePath)}: {newMethod.Identifier} " +
                    "uses a state machine or lambda and requires a full build.");
        }

        var edits = changes.Select(pair => new SemanticEdit(SemanticEditKind.Update,
            _current.GetSemanticModel(pair.Old.SyntaxTree).GetDeclaredSymbol(pair.Old)!,
            next.GetSemanticModel(pair.New.SyntaxTree).GetDeclaredSymbol(pair.New)!, null, null, default));
        using var metadata = new MemoryStream();
        using var il = new MemoryStream();
        using var pdb = new MemoryStream();
        var result = next.EmitDifference(_baseline!, edits, _ => false, metadata, il, pdb, default);
        Check(result.Diagnostics);
        if (!result.Success) throw new InvalidOperationException("Could not emit method updates. Use DLL replacement.");
        byte[] md = metadata.ToArray(), code = il.ToArray(), symbols = pdb.ToArray();
        return game =>
        {
            MetadataUpdater.ApplyUpdate(game, md, code, symbols);
            _current = next;
            _baseline = result.Baseline!;
        };
    }

    private static void Check(IEnumerable<Diagnostic> diagnostics)
    {
        if (diagnostics.FirstOrDefault(d => d.Severity == DiagnosticSeverity.Error) is { } error)
            throw new InvalidOperationException(error.ToString());
    }

    // Compare everything except concrete method bodies, including field initializers,
    // attributes, usings and signatures. Never apply a supported subset of a larger edit.
    private void Compare(SyntaxTree before, SyntaxTree after,
        List<(MethodDeclarationSyntax, MethodDeclarationSyntax)> changes)
    {
        static SyntaxNode Declarations(SyntaxTree tree, out MethodDeclarationSyntax[] methods)
        {
            var root = tree.GetRoot();
            methods = root.DescendantNodes().OfType<MethodDeclarationSyntax>()
                .Where(m => m.Body != null || m.ExpressionBody != null).ToArray();
            return root.ReplaceNodes(methods, (_, m) => m.WithExpressionBody(null)
                .WithSemicolonToken(default).WithBody(SyntaxFactory.Block()));
        }

        var oldRoot = Declarations(before, out var oldMethods);
        var newRoot = Declarations(after, out var newMethods);
        if (oldMethods.Length != newMethods.Length || !SyntaxFactory.AreEquivalent(oldRoot, newRoot))
            throw NeedsBuild($"{Path.GetFileName(after.FilePath)}: only existing method bodies can change.");

        foreach (var (oldMethod, newMethod) in oldMethods.Zip(newMethods))
        {
            if (SyntaxFactory.AreEquivalent(oldMethod, newMethod)) continue;
            changes.Add((oldMethod, newMethod));
        }
    }

    private void Initialize()
    {
        var pe = new PEReader(new MemoryStream(image, writable: false));
        var metadata = pe.GetMetadataReader();
        Name = metadata.GetString(metadata.GetAssemblyDefinition().Name);
        ModuleId = metadata.GetGuid(metadata.GetModuleDefinition().Mvid);
        var entry = pe.ReadDebugDirectory().SingleOrDefault(d => d.Type == DebugDirectoryEntryType.EmbeddedPortablePdb);
        if (entry.DataSize == 0)
            throw new InvalidOperationException("Missing editor debug information. Recompile C# before PIE.");
        using var provider = pe.ReadEmbeddedPortablePdbDebugDirectoryData(entry);
        var pdb = provider.GetMetadataReader();
        var embeddedSource = new Guid("0e8a571b-6926-466e-b4ad-8ab04611f5fe");
        var documents = new Dictionary<string, SourceText>(StringComparer.OrdinalIgnoreCase);
        foreach (var handle in pdb.Documents)
        {
            var path = pdb.GetString(pdb.GetDocument(handle).Name);
            var info = pdb.GetCustomDebugInformation(handle)
                .FirstOrDefault(h => pdb.GetGuid(pdb.GetCustomDebugInformation(h).Kind) == embeddedSource);
            if (info.IsNil) continue;
            byte[] blob = pdb.GetBlobBytes(pdb.GetCustomDebugInformation(info).Value);
            using var data = new MemoryStream(blob, 4, blob.Length - 4);
            using Stream source = BitConverter.ToInt32(blob) == 0 ? data : new DeflateStream(data, CompressionMode.Decompress);
            using var reader = new StreamReader(source, Encoding.UTF8);
            documents.Add(path, SourceText.From(reader.ReadToEnd(), Encoding.UTF8));
        }
        _project = documents.Keys.Single(p => p.EndsWith(".csproj", StringComparison.OrdinalIgnoreCase));
        _projectText = documents[_project].ToString();
        string folder = Path.GetDirectoryName(_project)!;
        var rsp = documents.Single(d => Path.GetFileName(d.Key) == "Orbit.Methods.rsp").Value;
        var args = CSharpCommandLineParser.Default.Parse(rsp.Lines.Where(l => l.Span.Length > 0).Select(l => l.ToString()), folder, null);
        Check(args.Errors);
        foreach (var file in args.SourceFiles)
        {
            if (!documents.ContainsKey(file.Path)) throw new InvalidDataException($"Missing editor source: {file.Path}");
            if (file.Path.StartsWith(folder + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                _files.Add(file.Path);
        }
        var trees = documents.Where(d => d.Key.EndsWith(".cs", StringComparison.OrdinalIgnoreCase))
            .Select(d => CSharpSyntaxTree.ParseText(d.Value, args.ParseOptions, d.Key));
        // A later editor build may have overwritten a ProjectReference on disk.
        var references = args.MetadataReferences.Select(r =>
            images != null && images.TryGetValue(Path.GetFileNameWithoutExtension(r.Reference), out var dependency)
                ? MetadataReference.CreateFromImage(dependency, r.Properties)
                : MetadataReference.CreateFromFile(r.Reference, r.Properties));
        _current = CSharpCompilation.Create(Name, trees, references, args.CompilationOptions);
        Check(_current.GetDiagnostics());

        StandaloneSignatureHandle Locals(MethodDefinitionHandle method)
        {
            var definition = pe.GetMetadataReader().GetMethodDefinition(method);
            return definition.RelativeVirtualAddress == 0 ? default : pe.GetMethodBody(definition.RelativeVirtualAddress).LocalSignature;
        }
        _baseline = EmitBaseline.CreateInitialBaseline(_current, ModuleMetadata.CreateFromImage(image), _ => default, Locals, true);
    }
}
