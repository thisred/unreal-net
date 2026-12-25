namespace Orbit.Bindings;

// Declared on SDK roots only. User scripts inherit normally, without specifying native headers.
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
internal sealed class NativeObjectBaseAttribute(string header, params string[] reservedMembers) : Attribute
{
    internal string Header { get; } = header;
    internal string[] ReservedMembers { get; } = reservedMembers;
    public string? Module { get; set; }
    public string? Plugin { get; set; }
}

/// <summary>Base for managed save records. Create a transient record with World.NewObject&lt;T&gt;().</summary>
[NativeObjectBase("GameFramework/SaveGame.h")]
public abstract class USaveGame : UObject
{
    protected USaveGame() { }
}
