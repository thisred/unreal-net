using System.Collections.Immutable;
using System.Composition;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CodeActions;
using Microsoft.CodeAnalysis.CodeFixes;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;
using Microsoft.CodeAnalysis.Formatting;
using Microsoft.CodeAnalysis.Rename;

namespace Orbit.BehaviorGenerator;

[ExportCodeFixProvider(LanguageNames.CSharp, Name = nameof(BindingCodeFixes)), Shared]
public sealed class BindingCodeFixes : CodeFixProvider
{
    public override ImmutableArray<string> FixableDiagnosticIds => ["ORBIT101", "ORBIT102", "ORBIT103", "ORBIT104"];
    public override FixAllProvider GetFixAllProvider() => WellKnownFixAllProviders.BatchFixer;

    public override async Task RegisterCodeFixesAsync(CodeFixContext context)
    {
        var doc = context.Document;
        if (await doc.GetSyntaxRootAsync(context.CancellationToken).ConfigureAwait(false) is not { } root) return;
        foreach (var diagnostic in context.Diagnostics)
        {
            var token = root.FindToken(diagnostic.Location.SourceSpan.Start);
            if (token.Parent == null) continue;
            void Replace(string title, SyntaxNode old, SyntaxNode replacement) =>
                context.RegisterCodeFix(CodeAction.Create(title, _ => Task.FromResult(doc.WithSyntaxRoot(
                    root.ReplaceNode(old, replacement.WithAdditionalAnnotations(Formatter.Annotation)))), diagnostic.Id), diagnostic);
            switch (diagnostic.Id)
            {
                case "ORBIT101":
                    var type = token.Parent.FirstAncestorOrSelf<ClassDeclarationSyntax>();
                    if (type == null || diagnostic.Properties["Prefix"] is not { } prefix) break;
                    var model = await doc.GetSemanticModelAsync(context.CancellationToken).ConfigureAwait(false);
                    if (model?.GetDeclaredSymbol(type, context.CancellationToken) is not INamedTypeSymbol symbol) break;
                    string name = prefix + symbol.Name;
                    if (symbol.ContainingNamespace.GetTypeMembers(name).Length != 0) break;
                    context.RegisterCodeFix(CodeAction.Create($"Rename class and references to {name}",
                        ct => Renamer.RenameSymbolAsync(doc.Project.Solution, symbol, new SymbolRenameOptions(), name, ct),
                        diagnostic.Id), diagnostic);
                    break;
                case "ORBIT102":
                    // Never discard a user initializer, accessor body or restricted setter.
                    if (token.Parent.FirstAncestorOrSelf<PropertyDeclarationSyntax>() is not
                        { Parent: ClassDeclarationSyntax owner, Initializer: null, AccessorList: { } list } prop ||
                        !prop.Modifiers.Any(SyntaxKind.PublicKeyword) || prop.Modifiers.Any(SyntaxKind.PartialKeyword) ||
                        prop.Modifiers.Any(SyntaxKind.StaticKeyword) || list.Accessors.Count != 2 ||
                        !list.Accessors.Any(a => a.IsKind(SyntaxKind.SetAccessorDeclaration)) ||
                        list.Accessors.Any(a => a.Modifiers.Count != 0 || a.Body != null || a.ExpressionBody != null)) break;
                    var changed = owner.ReplaceNode(prop, prop.AddModifiers(SyntaxFactory.Token(SyntaxKind.PartialKeyword)));
                    if (!changed.Modifiers.Any(SyntaxKind.PartialKeyword))
                        changed = changed.AddModifiers(SyntaxFactory.Token(SyntaxKind.PartialKeyword));
                    Replace("Make class and live property partial", owner, changed);
                    break;
                case "ORBIT103":
                case "ORBIT104":
                    if (token.Parent.FirstAncestorOrSelf<AttributeSyntax>() is not { ArgumentList: { } args }) break;
                    bool enable = diagnostic.Id == "ORBIT103";
                    string option = enable ? "Replicated" : "VisibleInstanceOnly";
                    var value = SyntaxFactory.LiteralExpression(enable ? SyntaxKind.TrueLiteralExpression : SyntaxKind.FalseLiteralExpression);
                    var existing = args.Arguments.FirstOrDefault(a => a.NameEquals?.Name.Identifier.ValueText == option);
                    var updated = existing != null
                        ? args.ReplaceNode(existing.Expression, value.WithTriviaFrom(existing.Expression))
                        : args.AddArguments(SyntaxFactory.AttributeArgument(value).WithNameEquals(
                            SyntaxFactory.NameEquals(SyntaxFactory.IdentifierName(option))));
                    Replace(enable ? "Enable replication" : "Keep BlueprintReadWrite", args, updated);
                    break;
            }
        }
    }
}
