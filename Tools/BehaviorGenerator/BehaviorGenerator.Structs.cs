using System.Text;
using Microsoft.CodeAnalysis;

namespace Orbit.BehaviorGenerator;

public sealed partial class BehaviorGenerator
{
    private static bool TryEmitStructProperty(IPropertySymbol property, SourceProductionContext context, out string source)
    {
        source = "";
        if (property.Type is not INamedTypeSymbol
            {
                TypeKind: TypeKind.Struct, IsGenericType: false, IsRefLikeType: false,
                DeclaredAccessibility: Accessibility.Public, ContainingType: null
            } type ||
            type.Name.Length < 2 || type.Name[0] != 'F')
        {
            Error(context, property, "Expected a public non-generic top-level [UStruct] named F...");
            return false;
        }

        var fields = type.GetMembers().OfType<IFieldSymbol>().Where(f => !f.IsStatic).ToArray();
        var members = type.GetMembers().OfType<IPropertySymbol>().Where(p => !p.IsStatic)
            .OrderBy(p => p.Name, StringComparer.Ordinal).ToArray();
        if (members.Length == 0 || fields.Length != members.Length ||
            fields.Any(f => !f.IsImplicitlyDeclared || f.AssociatedSymbol is not IPropertySymbol))
        {
            Error(context, property, "A [UStruct] must store its data exclusively in [UProperty] auto-properties.");
            return false;
        }

        string name = Escape(property.Name);
        string declaration = TypeName(type);
        var reads = new StringBuilder();
        var writes = new StringBuilder();
        foreach (var member in members)
        {
            string? accessor = Accessor(member.Type);
            var attributes = member.GetAttributes().Where(a => a.AttributeClass?.ToDisplayString() is
                "Orbit.Contracts.UPropertyAttribute" or "Orbit.Contracts.OrbitPropertyAttribute").ToArray();
            if (member.IsIndexer || member.DeclaredAccessibility != Accessibility.Public ||
                member.GetMethod?.DeclaredAccessibility != Accessibility.Public ||
                member.SetMethod is not { DeclaredAccessibility: Accessibility.Public, IsInitOnly: false } ||
                attributes.Length != 1 || attributes[0].ConstructorArguments.Length != 0 ||
                accessor is not ("Int32" or "Single" or "Boolean" or "String" or "LiveVector" or "IntArray"))
            {
                Error(context, property, $"Expected [UProperty] public get/set on {type.Name}.{member.Name} with type int, float, bool, string, FVector or int[].");
                return false;
            }
            string field = Escape(member.Name);
            reads.AppendLine($"            result.{field} = reader.Read{accessor}();");
            writes.AppendLine($"            writer.Write{accessor}(value.{field});");
        }
        source = $$"""
            public partial {{declaration}} {{name}}
                {
                    get
                    {
                        var reader = this.ReadScriptStruct(nameof(this.{{name}}));
                        var result = default({{declaration}});
            {{reads}}            reader.EnsureComplete();
                        return result;
                    }
                    set
                    {
                        var writer = new global::Orbit.Bindings.ScriptStructWriter();
            {{writes}}            this.WriteScriptStruct(nameof(this.{{name}}), writer);
                    }
                }
            """;
        return true;
    }
}
