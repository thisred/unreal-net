using System.IO.Compression;
using System.Reflection;
using System.Reflection.Metadata;
using System.Reflection.PortableExecutable;
using System.Runtime.Loader;
using System.Text;
using System.Xml.Linq;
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
    // Inserted replacements never erase their original CLR signature.
    private readonly HashSet<string> _retired = new(StringComparer.Ordinal);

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
        var added = Directory.EnumerateFiles(folder, "*.cs", SearchOption.AllDirectories).Where(p =>
            !Path.GetRelativePath(folder, p).Split(Path.DirectorySeparatorChar).Any(s => s is "bin" or "obj") &&
            !_files.Contains(p)).Order(StringComparer.Ordinal).ToArray();

        var next = _current;
        var changed = new List<(SyntaxTree? Before, SyntaxTree After)>();
        foreach (var tree in _current.SyntaxTrees)
        {
            if (!_files.Contains(tree.FilePath)) continue;
            if (!File.Exists(tree.FilePath))
                throw NeedsBuild($"Source removed: {Path.GetRelativePath(folder, tree.FilePath)}.");
            var text = SourceText.From(File.ReadAllText(tree.FilePath), Encoding.UTF8);
            if (tree.GetText().ContentEquals(text)) continue;
            var edited = tree.WithChangedText(text);
            Check(edited.GetDiagnostics());
            changed.Add((tree, edited));
            next = next.ReplaceSyntaxTree(tree, edited);
        }
        foreach (string file in added)
        {
            if (!DefaultCompileItem(folder, file))
                throw NeedsBuild($"Source added: {Path.GetRelativePath(folder, file)}. Project inclusion is uncertain.");
            var tree = CSharpSyntaxTree.ParseText(File.ReadAllText(file), (CSharpParseOptions)_current.SyntaxTrees.First().Options,
                file, Encoding.UTF8);
            Check(tree.GetDiagnostics());
            changed.Add((null, tree));
            next = next.AddSyntaxTrees(tree);
        }
        if (changed.Count == 0) return null;
        var plan = new MethodPlan(this, next);
        foreach (var (before, after) in changed) plan.Compare(before, after);
        var edits = plan.Finish(changed);
        if (edits.Count == 0) return null;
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
            _files.UnionWith(added);
            _retired.UnionWith(plan.Retired);
        };
    }

    private static void Check(IEnumerable<Diagnostic> diagnostics)
    {
        if (diagnostics.FirstOrDefault(d => d.Severity == DiagnosticSeverity.Error) is { } error)
            throw new InvalidOperationException(error.ToString());
    }

    // The rsp records existing Compile items, not future globs. Only infer the plain SDK default.
    private bool DefaultCompileItem(string folder, string file)
    {
        var project = XElement.Parse(_projectText);
        if ((string?)project.Attribute("Sdk") != "Microsoft.NET.Sdk" ||
            Directory.EnumerateFiles(folder, "*.csproj").Skip(1).Any() ||
            project.Descendants().Any(e => e.Name.LocalName is "Compile" or "Import" or "Sdk" or "PackageReference" or
                "EnableDefaultItems" or "EnableDefaultCompileItems" or "BaseOutputPath" or "BaseIntermediateOutputPath" or
                "DefaultItemExcludes" or "DefaultItemExcludesInProjectFolder" or "DefaultExcludesInProjectFolder")) return false;
        var directory = new DirectoryInfo(Path.GetDirectoryName(file)!);
        while (!directory.FullName.Equals(folder, StringComparison.OrdinalIgnoreCase))
        {
            if (directory.Name.StartsWith('.') || directory.EnumerateFiles("*.csproj").Any()) return false;
            directory = directory.Parent!;
        }
        for (; directory != null; directory = directory.Parent)
            if (File.Exists(Path.Combine(directory.FullName, "Directory.Build.props")) ||
                File.Exists(Path.Combine(directory.FullName, "Directory.Build.targets"))) return false;
        return true;
    }

    private sealed class MethodPlan(MethodCompiler compiler, CSharpCompilation next)
    {
        private readonly CSharpCompilation _before = compiler._current;
        private readonly List<SemanticEdit> _edits = [];
        private readonly Dictionary<MethodDeclarationSyntax, MethodDeclarationSyntax> _previous = [];
        private readonly HashSet<MethodDeclarationSyntax> _updates = [];
        private readonly HashSet<ISymbol> _inserted = new(SymbolEqualityComparer.Default);
        private readonly HashSet<IMethodSymbol> _oldHelpers = new(SymbolEqualityComparer.Default);
        private readonly HashSet<IMethodSymbol> _newHelpers = new(SymbolEqualityComparer.Default);
        internal readonly HashSet<string> Retired = new(StringComparer.Ordinal);

        private static MethodDeclarationSyntax Signature(MethodDeclarationSyntax method) =>
            method.WithExpressionBody(null).WithSemicolonToken(default).WithBody(SyntaxFactory.Block());

        private static MethodDeclarationSyntax[] Methods(SyntaxNode root) =>
            root.DescendantNodes().OfType<MethodDeclarationSyntax>().Where(m => m.Body != null || m.ExpressionBody != null).ToArray();

        private void Pair(MethodDeclarationSyntax oldMethod, MethodDeclarationSyntax newMethod)
        {
            _previous.Add(newMethod, oldMethod);
            if (!SyntaxFactory.AreEquivalent(oldMethod, newMethod)) _updates.Add(newMethod);
        }

        internal void Compare(SyntaxTree? before, SyntaxTree after)
        {
            var oldRoot = before?.GetRoot();
            var newRoot = after.GetRoot();
            var oldMethods = oldRoot == null ? [] : Methods(oldRoot);
            var newMethods = Methods(newRoot);
            // Avoid binding the entire project for the common body-only change.
            if (oldRoot != null && oldMethods.Length == newMethods.Length && SyntaxFactory.AreEquivalent(
                oldRoot.ReplaceNodes(oldMethods, (_, m) => Signature(m)), newRoot.ReplaceNodes(newMethods, (_, m) => Signature(m))))
            {
                foreach (var (oldMethod, newMethod) in oldMethods.Zip(newMethods)) Pair(oldMethod, newMethod);
                return;
            }

            string reason = before == null ? $"Source added: {Path.GetFileName(after.FilePath)}." :
                $"{Path.GetFileName(after.FilePath)}: only existing method bodies and safe helper declarations can change.";
            var model = next.GetSemanticModel(after);
            var original = before == null ? null : _before.GetSemanticModel(before);
            string TypeName(ClassDeclarationSyntax node, SemanticModel source) =>
                source.GetDeclaredSymbol(node)?.ToDisplayString(SymbolDisplayFormat.FullyQualifiedFormat) ?? throw compiler.NeedsBuild(reason);
            var known = oldRoot?.DescendantNodes().OfType<ClassDeclarationSyntax>()
                .Select(c => TypeName(c, original!)).ToHashSet(StringComparer.Ordinal) ?? [];
            var inserted = newRoot.DescendantNodes().OfType<ClassDeclarationSyntax>()
                .Where(c => !known.Contains(TypeName(c, model))).ToHashSet();
            foreach (var node in inserted)
            {
                var type = model.GetDeclaredSymbol(node)!;
                if (node.AttributeLists.Count != 0 || node.BaseList != null || node.ParameterList != null ||
                    type.IsGenericType || type.DeclaringSyntaxReferences.Length != 1 ||
                    type.DeclaredAccessibility is not (Accessibility.Private or Accessibility.Internal) ||
                    node.Modifiers.Any(m => m.Kind() is not (SyntaxKind.InternalKeyword or SyntaxKind.PrivateKeyword or
                        SyntaxKind.StaticKeyword or SyntaxKind.SealedKeyword)) ||
                    node.Members.Any(m => m is not MethodDeclarationSyntax))
                    throw compiler.NeedsBuild(reason);
                foreach (var method in node.Members.Cast<MethodDeclarationSyntax>())
                {
                    Ordinary(method, model, reason);
                    CheckBody(method);
                }
                Insert(type);
            }
            if (oldRoot == null)
            {
                var unit = (CompilationUnitSyntax)newRoot;
                if (inserted.Count == 0 || unit.AttributeLists.Count != 0 || unit.Usings.Any(u => u.GlobalKeyword != default) ||
                    unit.DescendantNodes().OfType<MemberDeclarationSyntax>().Any(m =>
                        m is not (BaseNamespaceDeclarationSyntax or ClassDeclarationSyntax) && m.Parent is not ClassDeclarationSyntax))
                    throw compiler.NeedsBuild(reason);
                return;
            }
            newMethods = newMethods.Where(m => m.Parent is not ClassDeclarationSyntax c || !inserted.Contains(c)).ToArray();
            if (!SyntaxFactory.AreEquivalent(oldRoot.RemoveNodes(oldMethods, SyntaxRemoveOptions.KeepNoTrivia),
                newRoot.RemoveNodes(newMethods.Cast<SyntaxNode>().Concat(inserted), SyntaxRemoveOptions.KeepNoTrivia)))
                throw compiler.NeedsBuild(reason);

            // Match by owner and declaration, never by position. Inserting a method before an
            // existing one must not transfer its live delegates or call sites to a different slot.
            string Key(MethodDeclarationSyntax method, SemanticModel source) =>
                source.GetDeclaredSymbol(method)?.ContainingType.ToDisplayString(SymbolDisplayFormat.FullyQualifiedFormat)
                    + "." + method.Identifier.ValueText;
            var remaining = newMethods.GroupBy(m => Key(m, model)).ToDictionary(g => g.Key, g => g.ToList());
            foreach (var oldMethod in oldMethods)
            {
                if (!remaining.TryGetValue(Key(oldMethod, original!), out var candidates) || candidates.Count == 0)
                    throw compiler.NeedsBuild(reason);
                var match = candidates.Find(m => SyntaxFactory.AreEquivalent(Signature(m), Signature(oldMethod)));
                if (match != null)
                    Pair(oldMethod, match);
                else
                {
                    if (candidates.Count != 1) throw compiler.NeedsBuild(reason);
                    match = candidates[0];
                    ReplaceHelper(oldMethod, original!, match, model, reason);
                }
                candidates.Remove(match);
            }
            foreach (var method in remaining.Values.SelectMany(group => group))
            {
                Insert(Ordinary(method, model, reason));
                CheckBody(method);
            }
        }

        private void Insert(ISymbol symbol)
        {
            _inserted.Add(symbol);
            _edits.Add(new SemanticEdit(SemanticEditKind.Insert, null, symbol, null, null, default));
        }

        private IMethodSymbol Ordinary(MethodDeclarationSyntax node, SemanticModel model, string reason)
        {
            var method = model.GetDeclaredSymbol(node) ?? throw compiler.NeedsBuild(reason);
            var owner = method.ContainingType;
            if (method.MethodKind != MethodKind.Ordinary || method.IsGenericMethod || owner.IsGenericType ||
                owner.TypeKind != TypeKind.Class || node.AttributeLists.Count != 0 || node.ParameterList.Parameters.Any(
                    p => p.AttributeLists.Count != 0 || p.Modifiers.Count != 0) ||
                node.Modifiers.Any(m => m.Kind() is not (SyntaxKind.PrivateKeyword or SyntaxKind.InternalKeyword or
                    SyntaxKind.PublicKeyword or SyntaxKind.StaticKeyword)) ||
                method.Name.StartsWith("__Orbit", StringComparison.Ordinal) || method.Name.EndsWith("_Implementation", StringComparison.Ordinal) ||
                owner.GetMembers(method.Name).Length != 1 || owner.AllInterfaces.Any(i => i.GetMembers(method.Name).Length != 0))
                throw compiler.NeedsBuild(reason);
            for (var parent = owner.BaseType; parent != null; parent = parent.BaseType)
                if (parent.GetMembers(method.Name).Length != 0) throw compiler.NeedsBuild(reason);
            foreach (var other in model.Compilation.GetSymbolsWithName(method.Name, SymbolFilter.Member))
                for (var parent = other.ContainingType?.BaseType; parent != null; parent = parent.BaseType)
                    if (SymbolEqualityComparer.Default.Equals(parent, owner)) throw compiler.NeedsBuild(reason);
            return method;
        }

        private void ReplaceHelper(MethodDeclarationSyntax oldMethod, SemanticModel before,
            MethodDeclarationSyntax newMethod, SemanticModel after, string reason)
        {
            var previous = Ordinary(oldMethod, before, reason);
            var current = Ordinary(newMethod, after, reason);
            // Retain the original method in metadata. Never emit a duplicate signature, even
            // when the source goes back to a signature retired in an earlier generation.
            static string Slot(IMethodSymbol m) => m.ContainingType.ToDisplayString(SymbolDisplayFormat.FullyQualifiedFormat)
                + "." + m.Name + "(" + string.Join(",", m.Parameters.Select(p => p.Type.SpecialType)) + ")";
            if (previous.DeclaredAccessibility != Accessibility.Private ||
                !SyntaxFactory.AreEquivalent(Signature(oldMethod).WithParameterList(newMethod.ParameterList), Signature(newMethod)) ||
                previous.Parameters.Concat(current.Parameters).Any(p => p.Type.SpecialType is < SpecialType.System_Boolean or > SpecialType.System_String) ||
                Slot(previous) == Slot(current) || compiler._retired.Contains(Slot(current)))
                throw compiler.NeedsBuild(reason);
            CheckBody(oldMethod);
            CheckBody(newMethod);
            Retired.Add(Slot(previous));
            _oldHelpers.Add(previous);
            _newHelpers.Add(current);
            Insert(current);
        }

        private void CheckBody(MethodDeclarationSyntax method)
        {
            if (method.Modifiers.Any(SyntaxKind.AsyncKeyword) || method.DescendantNodes().Any(n => n is
                YieldStatementSyntax or AnonymousFunctionExpressionSyntax or QueryExpressionSyntax ||
                n is LocalFunctionStatementSyntax local && local.Modifiers.Any(SyntaxKind.AsyncKeyword)))
                throw compiler.NeedsBuild($"{Path.GetFileName(method.SyntaxTree.FilePath)}: {method.Identifier} " +
                    "uses a state machine or lambda and requires a full build.");
        }

        internal List<SemanticEdit> Finish(List<(SyntaxTree? Before, SyntaxTree After)> changed)
        {
            if (_edits.Count != 0)
                Check(next.GetDiagnostics());
            else
                foreach (var (_, tree) in changed) Check(next.GetSemanticModel(tree).GetDiagnostics());
            if (_oldHelpers.Count != 0) CheckUses(_before, _oldHelpers);
            if (_inserted.Count != 0) CheckUses(next, _newHelpers);
            foreach (var method in _updates)
            {
                var previous = _previous.GetValueOrDefault(method, method);
                CheckBody(previous);
                CheckBody(method);
                _edits.Add(new SemanticEdit(SemanticEditKind.Update,
                    _before.GetSemanticModel(previous.SyntaxTree).GetDeclaredSymbol(previous)!,
                    next.GetSemanticModel(method.SyntaxTree).GetDeclaredSymbol(method)!, null, null, default));
            }
            return _edits;
        }

        private void CheckUses(CSharpCompilation compilation, HashSet<IMethodSymbol> helpers)
        {
            var helperNames = helpers.Select(m => m.Name).ToHashSet(StringComparer.Ordinal);
            var names = new HashSet<string>(helperNames, StringComparer.Ordinal);
            if (compilation == next) names.UnionWith(_inserted.Select(s => s.Name));
            var called = new HashSet<IMethodSymbol>(SymbolEqualityComparer.Default);
            foreach (var tree in compilation.SyntaxTrees)
            {
                var model = compilation.GetSemanticModel(tree);
                foreach (var node in tree.GetRoot().DescendantNodes())
                {
                    if (node is LiteralExpressionSyntax literal && helperNames.Contains(literal.Token.ValueText))
                        throw compiler.NeedsBuild($"Possible reflection reference to {literal.Token.ValueText}.");
                    if (node is not SimpleNameSyntax name || !names.Contains(name.Identifier.ValueText)) continue;
                    var info = model.GetSymbolInfo(name);
                    if (info.Symbol is not IMethodSymbol target || !helpers.Contains(target))
                    {
                        if (info.Symbol == null && helperNames.Contains(name.Identifier.ValueText))
                            throw compiler.NeedsBuild($"Ambiguous helper reference: {name}.");
                        // A new class or instance method can shadow an imported type or an
                        // extension. Never let unaffected code silently acquire new bindings.
                        if (compilation == next && info.Symbol != null && _inserted.Contains(info.Symbol))
                        {
                            var body = name.FirstAncestorOrSelf<MethodDeclarationSyntax>();
                            var owner = body == null ? null : model.GetDeclaredSymbol(body);
                            if (body == null || owner == null || !_updates.Contains(body) &&
                                !_inserted.Contains(owner) && !_inserted.Contains(owner.ContainingType))
                                throw compiler.NeedsBuild($"New declaration changes an existing binding: {name}.");
                        }
                        continue;
                    }
                    SyntaxNode probe = name.Parent is MemberAccessExpressionSyntax access && access.Name == name ? access : name;
                    var caller = name.FirstAncestorOrSelf<MethodDeclarationSyntax>();
                    if (probe.Parent is not InvocationExpressionSyntax call || call.Expression != probe || caller == null ||
                        model.GetSymbolInfo(call).Symbol is not IMethodSymbol ||
                        caller.AttributeLists.Any(a => a.Span.Contains(name.Span)))
                        throw compiler.NeedsBuild($"{name} is not exclusively called from method bodies.");
                    called.Add(target);
                    // An unchanged source call can still bind a different signature (e.g. a
                    // new optional parameter). Include it even in an otherwise untouched file.
                    if (compilation == next && (_previous.ContainsKey(caller) || _before.ContainsSyntaxTree(tree)))
                        _updates.Add(caller);
                }
            }
            if (!called.SetEquals(helpers))
                throw compiler.NeedsBuild("A private helper has no statically known callers.");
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
