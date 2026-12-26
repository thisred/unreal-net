namespace Orbit.Contracts;

[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class UClassAttribute : Attribute
{
    /// <summary>Select the default pawn for generated GameModes.</summary>
    public bool DefaultPawn { get; set; }

    /// <summary>Select the player controller for generated GameModes.</summary>
    public bool DefaultPlayerController { get; set; }

    /// <summary>On a GameMode, select a concrete managed GameState from the same UE rules family.</summary>
    public Type? GameState { get; set; }

    /// <summary>On a GameMode, select the managed PlayerState that UE creates for each participant.</summary>
    public Type? PlayerState { get; set; }
}

/// <summary>Expose a public I-prefixed C# interface as a native Blueprint interface.</summary>
[AttributeUsage(AttributeTargets.Interface, Inherited = false)]
public sealed class UInterfaceAttribute : Attribute
{
}

[AttributeUsage(AttributeTargets.Enum)]
public sealed class UEnumAttribute : Attribute
{
}

[AttributeUsage(AttributeTargets.Struct)]
public sealed class UStructAttribute : Attribute
{
    /// <summary>Generate a native FTableRowBase and a typed UDataTable reader on this partial struct.</summary>
    public bool DataTableRow { get; set; }
}

/// <summary>
/// Keep the previous serialized identity when renaming a [UStruct] or [UProperty] in the editor.
/// Supply the old C# identifier, including the F prefix on structs, and retain the marker after saving.
/// </summary>
[AttributeUsage(AttributeTargets.Struct | AttributeTargets.Property, Inherited = false)]
public sealed class FormerlySerializedAsAttribute(string name) : Attribute
{
    public string Name { get; } = name;
}

[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class OrbitScriptAttribute : Attribute
{
}

/// <summary>Bind a named Blueprint control to a public get-only partial property on a managed UUserWidget.</summary>
[AttributeUsage(AttributeTargets.Property, Inherited = false)]
public sealed class BindWidgetAttribute : Attribute
{
    /// <summary>Allow the control to be missing. The property must then be nullable.</summary>
    public bool Optional { get; set; }
}

/// <summary>Resolve an existing native or Blueprint component by name on this actor, without creating it.</summary>
[AttributeUsage(AttributeTargets.Property, Inherited = false)]
public sealed class BindComponentAttribute : Attribute
{
    /// <summary>UE component name. If omitted, use the C# property name.</summary>
    public string? Name { get; set; }
    /// <summary>Allow a missing component. A present component must always match the declared type.</summary>
    public bool Optional { get; set; }
}

/// <summary>Require a managed component's owner to be this project [UClass] actor or a subclass.</summary>
[AttributeUsage(AttributeTargets.Class, Inherited = true)]
public sealed class RequiresOwnerAttribute(Type ownerType) : Attribute
{
    public Type OwnerType { get; } = ownerType;
}

/// <summary>Create a default component on a [UClass] Actor. Use a public auto-property with a private setter.</summary>
[AttributeUsage(AttributeTargets.Property, Inherited = false)]
public sealed class DefaultComponentAttribute : Attribute
{
    /// <summary>Scene components attach to this named scene component, or the Actor's root if omitted.</summary>
    public string? Parent { get; set; }

    /// <summary>Use this scene component as the root of a direct AActor or AActor&lt;TState&gt; subclass.</summary>
    public bool Root { get; set; }
}

/// <summary>UE lifetime conditions for a replicated field. Runtime overrides and net groups are not field options.</summary>
public enum LifetimeCondition
{
    None = 0,
    InitialOnly = 1,
    OwnerOnly = 2,
    SkipOwner = 3,
    SimulatedOnly = 4,
    AutonomousOnly = 5,
    SimulatedOrPhysics = 6,
    InitialOrOwner = 7,
    ReplayOrOwner = 9,
    ReplayOnly = 10,
    SimulatedOnlyNoReplay = 11,
    SimulatedOrPhysicsNoReplay = 12,
    SkipReplay = 13,
    Never = 15
}

[AttributeUsage(AttributeTargets.Property)]
public class UPropertyAttribute : Attribute
{
    public bool BlueprintReadWrite { get; set; }
    /// <summary>Replicate a live Actor, component or registered UObject subobject property from the server.</summary>
    public bool Replicated { get; set; }
    /// <summary>Notify a void [UFunction] with no arguments or the previous value. Use nameof(OnRep_Score).</summary>
    public string? ReplicatedUsing { get; set; }
    /// <summary>Replicate an unordered struct array by a unique int property. Assign snapshots on the server.</summary>
    public string? FastArrayKey { get; set; }
    /// <summary>Restrict replication of this field. Requires Replicated or ReplicatedUsing.</summary>
    public LifetimeCondition Condition { get; set; }
    internal bool IsReplicated => Replicated || ReplicatedUsing != null;
    internal bool IsLive => BlueprintReadWrite || VisibleInstanceOnly || IsReplicated;
    /// <summary>Keep runtime state writable from C# and read-only on Blueprint instances.</summary>
    public bool VisibleInstanceOnly { get; set; }
    /// <summary>Details panel category. Separate nested categories with |.</summary>
    public string? Category { get; set; }
    /// <summary>Single-line help text shown in the editor.</summary>
    public string? ToolTip { get; set; }
    /// <summary>The C# name of a reflected bool on this class or a base class, optionally prefixed with !.</summary>
    public string? EditCondition { get; set; }
    /// <summary>Optional numeric limits for editing this field in the UE Details panel.</summary>
    public double ClampMin { get; set; } = double.NaN;
    public double ClampMax { get; set; } = double.NaN;
    internal object? DefaultValue { get; }
    internal bool HasMetadata => VisibleInstanceOnly || Category != null || ToolTip != null || EditCondition != null ||
        !double.IsNaN(ClampMin) || !double.IsNaN(ClampMax);

    public UPropertyAttribute()
    {
    }

    public UPropertyAttribute(int value)
    {
        DefaultValue = value;
    }

    public UPropertyAttribute(float value)
    {
        DefaultValue = value;
    }

    public UPropertyAttribute(double value)
    {
        DefaultValue = value;
    }

    public UPropertyAttribute(bool value)
    {
        DefaultValue = value;
    }
}

[AttributeUsage(AttributeTargets.Method)]
public class UFunctionAttribute : Attribute
{
    /// <summary>Also export NameWithStatus with a bCallSucceeded output for synchronous Blueprint calls.</summary>
    public bool ExposeCallStatus { get; set; }
    public bool BlueprintNativeEvent { get; set; }
    public bool BlueprintImplementableEvent { get; set; }
    /// <summary>Run on the server. Declare a public partial void RPC and a private void Name_Implementation.</summary>
    public bool Server { get; set; }
    /// <summary>Run on the Actor's owning client when called by the server.</summary>
    public bool Client { get; set; }
    /// <summary>Run on the server and relevant clients when called by the server.</summary>
    public bool NetMulticast { get; set; }
    /// <summary>Request reliable delivery for a Server, Client or NetMulticast RPC. Defaults to unreliable.</summary>
    public bool Reliable { get; set; }
}

/// <summary>Broadcasts a BlueprintAssignable dynamic multicast delegate on the UE instance.</summary>
[AttributeUsage(AttributeTargets.Method)]
public sealed class UDelegateAttribute : UFunctionAttribute
{
}

[AttributeUsage(AttributeTargets.Property | AttributeTargets.Method)]
public sealed class GeneratedBindingAttribute : Attribute
{
}

public sealed class OrbitPropertyAttribute : UPropertyAttribute
{
    public OrbitPropertyAttribute()
    {
    }

    public OrbitPropertyAttribute(int value) : base(value)
    {
    }

    public OrbitPropertyAttribute(float value) : base(value)
    {
    }

    public OrbitPropertyAttribute(double value) : base(value)
    {
    }

    public OrbitPropertyAttribute(bool value) : base(value)
    {
    }
}

public sealed class OrbitFunctionAttribute : UFunctionAttribute
{
}
