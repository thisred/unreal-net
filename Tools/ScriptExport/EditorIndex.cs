using System.Reflection;
using System.Reflection.Metadata;
using System.Reflection.PortableExecutable;
using System.Runtime.CompilerServices;
using System.Text;
using System.Text.Json;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;
using Microsoft.CodeAnalysis.Text;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

// Navigation is independent of the ABI manifest. Moving a file or adding a private
// reference must never require a new native build or invalidate a running game.
internal static class EditorIndex
{
    internal static string Serialize(IEnumerable<Type> scripts, string project)
    {
        var known = scripts.Where(t => t.IsDefined(typeof(UClassAttribute), false) ||
            t.IsDefined(typeof(UStructAttribute), false) || t.IsDefined(typeof(UEnumAttribute), false)).ToHashSet();
        var locations = new Dictionary<string, Location>(StringComparer.Ordinal);
        foreach (var group in known.GroupBy(t => t.Assembly))
        {
            var names = group.Select(t => t.FullName!).ToHashSet(StringComparer.Ordinal);
            foreach (var entry in Declarations(ReadSources(group.Key, project)))
                if (names.Contains(entry.Key)) locations.Add(entry.Key, entry.Value);
        }
        return JsonSerializer.Serialize(new
        {
            types = known.OrderBy(t => t.FullName, StringComparer.Ordinal).Select(t =>
            {
                var location = locations.GetValueOrDefault(t.FullName!);
                return new
                {
                    name = t.FullName, kind = Kind(t), file = location?.File ?? "", line = location?.Line ?? 0,
                    dependencies = Dependencies(t, known)
                };
            })
        });
    }

    private static string Kind(Type type)
    {
        if (type.IsEnum) return "Enum";
        if (type.IsValueType) return "Struct";
        if (type.IsAssignableTo(typeof(APlayerController))) return "PlayerController";
        if (type.IsAssignableTo(typeof(ACharacter))) return "Character";
        if (type.IsAssignableTo(typeof(APawn))) return "Pawn";
        if (type.IsAssignableTo(typeof(AActor))) return "Actor";
        if (type.IsAssignableTo(typeof(USceneComponent))) return "SceneComponent";
        if (type.IsAssignableTo(typeof(UActorComponent))) return "ActorComponent";
        return "Object";
    }

    private static SortedSet<string> Dependencies(Type owner, HashSet<Type> known)
    {
        var names = new SortedSet<string>(StringComparer.Ordinal);
        void Add(Type? type)
        {
            if (type == null) return;
            if (type != owner && known.Contains(type)) names.Add(type.FullName!);
            if (type.HasElementType) Add(type.GetElementType());
            foreach (var argument in type.GenericTypeArguments) Add(argument);
        }

        Add(owner.BaseType);
        const BindingFlags flags = BindingFlags.DeclaredOnly | BindingFlags.Instance | BindingFlags.Static |
            BindingFlags.Public | BindingFlags.NonPublic;
        foreach (var field in owner.GetFields(flags))
            if (!field.IsDefined(typeof(CompilerGeneratedAttribute), false)) Add(field.FieldType);
        foreach (var property in owner.GetProperties(flags))
        {
            Add(property.PropertyType);
            Add(property.GetCustomAttribute<ActorClassPropertyAttribute>(false)?.BaseType);
            foreach (var parameter in property.GetIndexParameters()) Add(parameter.ParameterType);
        }
        foreach (var method in owner.GetMethods(flags).Cast<MethodBase>().Concat(owner.GetConstructors(flags)))
        {
            if (method.IsDefined(typeof(CompilerGeneratedAttribute), false)) continue;
            if (method is MethodInfo info) Add(info.ReturnType);
            foreach (var parameter in method.GetParameters()) Add(parameter.ParameterType);
        }
        return names;
    }

    internal sealed record Location(string File, int Line, bool Marked);

    internal static Dictionary<string, Location> Declarations(IEnumerable<SyntaxTree> trees)
    {
        var locations = new Dictionary<string, Location>(StringComparer.Ordinal);
        foreach (var tree in trees.OrderBy(t => t.FilePath, StringComparer.Ordinal))
        {
            // Reflected declarations must be top-level and non-generic. Do not descend into nested classes or bodies.
            var nodes = tree.GetRoot().DescendantNodes(n => n is CompilationUnitSyntax or BaseNamespaceDeclarationSyntax);
            foreach (var declaration in nodes.OfType<BaseTypeDeclarationSyntax>())
            {
                if (declaration is TypeDeclarationSyntax { TypeParameterList: not null }) continue;
                var parts = declaration.Ancestors().OfType<BaseNamespaceDeclarationSyntax>().Reverse()
                    .SelectMany(ns => ns.Name.DescendantTokens().Where(t => t.IsKind(SyntaxKind.IdentifierToken)))
                    .Select(t => t.ValueText);
                string name = string.Join('.', parts.Append(declaration.Identifier.ValueText));
                bool marked = declaration.AttributeLists.SelectMany(a => a.Attributes).Any(a =>
                    a.Name.GetLastToken().ValueText is "UClass" or "UClassAttribute" or "UStruct" or
                        "UStructAttribute" or "UEnum" or "UEnumAttribute");
                if (locations.TryGetValue(name, out var old) && (old.Marked || !marked)) continue;
                int line = declaration.Identifier.GetLocation().GetLineSpan().StartLinePosition.Line + 1;
                locations[name] = new Location(tree.FilePath, line, marked);
            }
        }
        return locations;
    }

    // A document in the matching PDB identifies a real compiler input. Verify its checksum
    // before using a line number, since the source may have changed while the build ran.
    private static List<SyntaxTree> ReadSources(Assembly assembly, string project)
    {
        var trees = new List<SyntaxTree>();
        if (assembly.IsDynamic || string.IsNullOrEmpty(assembly.Location)) return trees;
        try
        {
            using var pe = new PEReader(File.OpenRead(assembly.Location));
            string symbols = Path.ChangeExtension(assembly.Location, ".pdb");
            if (!pe.TryOpenAssociatedPortablePdb(assembly.Location,
                    path => path == symbols && File.Exists(path) ? File.OpenRead(path) : null,
                    out var provider, out _) || provider == null) return trees;
            using var debug = provider;
            var pdb = debug.GetMetadataReader();
            var options = ParseOptions(pdb);
            foreach (var handle in pdb.Documents)
            {
                var doc = pdb.GetDocument(handle);
                string path = pdb.GetString(doc.Name);
                if (!Path.IsPathFullyQualified(path) || !path.EndsWith(".cs", StringComparison.OrdinalIgnoreCase)) continue;
                string file = Path.GetRelativePath(project, path).Replace('\\', '/');
                var parts = file.Split('/');
                if (parts[0] is not ("Managed" or "Features" or "Shared") ||
                    parts.Any(p => p is "obj" or "bin" or "Intermediate") ||
                    file.EndsWith(".g.cs", StringComparison.OrdinalIgnoreCase) || !File.Exists(path)) continue;
                var algorithm = pdb.GetGuid(doc.HashAlgorithm) == Sha256 ? SourceHashAlgorithm.Sha256 : SourceHashAlgorithm.Sha1;
                try
                {
                    using var stream = File.OpenRead(path);
                    var text = SourceText.From(stream, Encoding.UTF8, algorithm);
                    if (text.GetChecksum().AsSpan().SequenceEqual(pdb.GetBlobBytes(doc.Hash)))
                        trees.Add(CSharpSyntaxTree.ParseText(text, options, file));
                }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException or ArgumentException)
                {
                    // An editor can lock or replace one source during export. Keep indexing the rest.
                }
            }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or BadImageFormatException or ArgumentException)
        {
            // A binary-only module or missing debug data still contributes its types and dependencies.
        }
        return trees;
    }

    private static readonly Guid Sha256 = new("8829d00f-11b8-4213-878b-770e8597ac16");
    private static readonly Guid CompilationOptions = new("b5feec05-8cd0-4a83-96da-466284bb4bd8");

    private static CSharpParseOptions ParseOptions(MetadataReader pdb)
    {
        // Roslyn stores the actual conditional symbols (including GAME_PATCH) as NUL-delimited option pairs.
        foreach (var handle in pdb.CustomDebugInformation)
        {
            var record = pdb.GetCustomDebugInformation(handle);
            if (record.Parent.Kind != HandleKind.ModuleDefinition || pdb.GetGuid(record.Kind) != CompilationOptions) continue;
            var options = Encoding.UTF8.GetString(pdb.GetBlobBytes(record.Value)).Split('\0');
            for (int i = 0; i + 1 < options.Length; i += 2)
                if (options[i] == "define")
                    return CSharpParseOptions.Default.WithPreprocessorSymbols(options[i + 1].Split(',', StringSplitOptions.RemoveEmptyEntries));
        }
        return CSharpParseOptions.Default;
    }
}
