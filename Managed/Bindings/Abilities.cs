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

/// <summary>One reflected FGameplayAttributeData field on a generated UAttributeSet.</summary>
[AttributeUsage(AttributeTargets.Class, AllowMultiple = true, Inherited = false)]
public sealed class GameplayAttributeAttribute(string name, float initial) : Attribute
{
    public string Name { get; } = name;
    public float Initial { get; } = initial;
}

/// <summary>Additive modifier for the lifetime of a generated GameplayEffect.</summary>
[AttributeUsage(AttributeTargets.Class, AllowMultiple = true, Inherited = false)]
public sealed class GameplayModifierAttribute(Type set, string name, float amount) : Attribute
{
    public Type Set { get; } = set;
    public string Name { get; } = name;
    public float Amount { get; } = amount;
}

/// <summary>Commit on the server, await a GAS WaitDelay task, invoke the managed action and end.</summary>
[AttributeUsage(AttributeTargets.Class, Inherited = false)]
public sealed class DelayedServerAbilityAttribute(float seconds) : Attribute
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

    public static bool RegisterAttributes<T>(UActorComponent component) where T : UObject =>
        Command(component, 3, typeof(T));

    public static bool AddCue(UActorComponent component, FGameplayTag cue) => Command(component, 4, null, cue);
    public static bool RemoveCue(UActorComponent component, FGameplayTag cue) => Command(component, 5, null, cue);

    public static float GetAttribute<T>(UActorComponent component, string attribute, bool baseValue = false) where T : UObject =>
        AttributeValue<T>(component, attribute, baseValue ? 1 : 0, 0f);

    public static void SetAttributeBase<T>(UActorComponent component, string attribute, float value) where T : UObject
    {
        if (!float.IsFinite(value)) throw new ArgumentOutOfRangeException(nameof(value));
        AttributeValue<T>(component, attribute, 2, value);
    }

    private static float AttributeValue<T>(UActorComponent component, string attribute, int action, float value) where T : UObject
    {
        ArgumentNullException.ThrowIfNull(component);
        ArgumentException.ThrowIfNullOrWhiteSpace(attribute);
        var world = component.World;
        if (action == 2 && (world.IsReloading || !world.ActiveObjects.Writable))
            throw new InvalidOperationException("Cannot modify GAS attributes during recovery.");
        var type = world.ActiveObjects.CheckObjectType(typeof(T));
        var call = (delegate* unmanaged[Cdecl]<ulong, int, char*, int, char*, int, float*, int>)
            world.Function(ActorWorld.AbilityAttributeSlot, recoverySafe: action is 0 or 1);
        fixed (char* owner = type, name = attribute)
        {
            int status = call(component.GetNativeKey(world), action, owner, type.Length, name, attribute.Length, &value);
            if (status != 0) throw new InvalidOperationException($"Cannot access GAS attribute {type}.{attribute} (status {status}).");
        }
        return value;
    }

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
