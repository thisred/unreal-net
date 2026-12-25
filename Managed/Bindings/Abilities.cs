namespace Orbit.Bindings;

/// <summary>Instanced, synchronous server ability. UE commits, dispatches Override_K2_ActivateAbility and ends the ability.</summary>
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class InstantServerAbilityAttribute : Attribute { }

/// <summary>Configures the default duration of a native GameplayEffect class, in seconds.</summary>
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class TimedGameplayEffectAttribute(float seconds) : Attribute
{
    public float Seconds { get; } = seconds;
}

/// <summary>Authority-side GAS operations on an actor-owned AbilitySystemComponent.</summary>
public static unsafe class AbilitySystem
{
    /// <summary>Returns false if another avatar is already associated with this component.</summary>
    public static bool Initialize(UActorComponent component) => Command(component, 0, null);

    /// <summary>Grants once per component and reuses that spec for subsequent activations.</summary>
    public static bool TryActivate<T>(UActorComponent component) where T : UObject => Command(component, 1, typeof(T));

    /// <summary>Applies an effect to its owner. Optional granted tag lasts until the active effect is removed.</summary>
    public static bool ApplyToSelf<T>(UActorComponent component, FGameplayTag grantedTag = default) where T : UObject
        => Command(component, 2, typeof(T), grantedTag);

    private static bool Command(UActorComponent component, int action, Type? type, FGameplayTag granted = default)
    {
        ArgumentNullException.ThrowIfNull(component);
        var world = component.World;
        if (world.IsReloading || !world.ActiveObjects.Writable)
            throw new InvalidOperationException("Cannot change abilities during script recovery.");
        string name = type == null ? "" : world.ActiveObjects.CheckObjectType(type);
        string tag = granted.IsEmpty ? "" : granted.Name.WireName;
        var command = (delegate* unmanaged[Cdecl]<ulong, int, char*, int, char*, int, int>)world.Function(ActorWorld.AbilityCommandSlot);
        fixed (char* value = name, key = tag)
        {
            int status = command(component.GetNativeKey(world), action, value, name.Length, key, tag.Length);
            if (status == -4) throw new InvalidOperationException("Expected a GameplayAbilities project, an ability system component and a matching generated class. Run prepare after adding GAS classes.");
            if (status < 0) AActor.Check(status);
            return status == 0;
        }
    }
}
