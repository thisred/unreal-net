namespace Orbit.Contracts;

[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class UClassAttribute : Attribute
{
}

[AttributeUsage(AttributeTargets.Enum)]
public sealed class UEnumAttribute : Attribute
{
}

[AttributeUsage(AttributeTargets.Struct)]
public sealed class UStructAttribute : Attribute
{
}

[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class OrbitScriptAttribute : Attribute
{
}

[AttributeUsage(AttributeTargets.Property)]
public class UPropertyAttribute : Attribute
{
    public bool BlueprintReadWrite { get; set; }
    internal object? DefaultValue { get; }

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

    public UPropertyAttribute(bool value)
    {
        DefaultValue = value;
    }
}

[AttributeUsage(AttributeTargets.Method)]
public class UFunctionAttribute : Attribute
{
    public bool BlueprintNativeEvent { get; set; }
    public bool BlueprintImplementableEvent { get; set; }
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

    public OrbitPropertyAttribute(bool value) : base(value)
    {
    }
}

public sealed class OrbitFunctionAttribute : UFunctionAttribute
{
}
