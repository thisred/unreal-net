namespace Orbit.Bindings;

// Declared on SDK roots only. User scripts inherit normally, without specifying native headers.
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
internal sealed class NativeObjectBaseAttribute(string header) : Attribute
{
    internal string Header { get; } = header;
}

/// <summary>Base for managed save records. Create a transient record with World.NewObject&lt;T&gt;().</summary>
[NativeObjectBase("GameFramework/SaveGame.h")]
public abstract class USaveGame : UObject
{
    protected USaveGame() { }
}
