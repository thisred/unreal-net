using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Game;

[UClass]
public sealed partial class AMonster : AActor<MonsterState>
{
    [UProperty(100)]
    public int MaxHealth { get; private set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int Health { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int LastNotifiedHealth { get; set; }

    [UProperty(1f, BlueprintReadWrite = true)]
    public partial float DamageScale { get; set; }

    [UProperty(true, BlueprintReadWrite = true)]
    public partial bool DamageEnabled { get; set; }

    public override void BeginPlay()
    {
        if (!IsValid() || MaxHealth <= 0)
        {
            throw new InvalidOperationException("Expected a live monster with positive MaxHealth.");
        }
        State.Begins++;
        Health = MaxHealth;
        State.LastObservedHealth = Health;
    }

    public override void Tick(float deltaSeconds)
    {
        State.Ticks++;
    }

    public override void OnReload()
    {
        if (!IsValid() || State.Begins != 1 || Health > MaxHealth)
        {
            throw new InvalidOperationException("Cannot restore this monster.");
        }
        State.LastObservedHealth = Health;
        State.Reloads++;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial int ComputeDamage(int damage);

    private int ComputeDamage_Implementation(int damage)
    {
        float scale = DamageScale;
        if (damage < 0 || !float.IsFinite(scale) || scale < 0)
        {
            return -1;
        }
        return (int)Math.Min(int.MaxValue, Math.Round((double)damage * scale * ScanRules.DamageMultiplier));
    }

    [UFunction(BlueprintImplementableEvent = true)]
    public partial void OnHealthChanged(int remaining);

    [UFunction]
    public int Hit(int damage)
    {
        if (damage < 0)
        {
            return -1;
        }
        if (!DamageEnabled)
        {
            return Health;
        }
        float scale = DamageScale;
        if (!float.IsFinite(scale) || scale < 0)
        {
            return -1;
        }
        // Both Blueprint callbacks may synchronously destroy the actor.
        int applied = ComputeDamage(damage);
        if (applied < 0 || !IsValid())
        {
            return -1;
        }
        int remaining = (int)Math.Max(0L, (long)Health - applied);
        Health = remaining;
        State.LastObservedHealth = remaining;
        OnHealthChanged(remaining);
        return remaining;
    }

    public override float TakeDamage(float damage)
    {
        return base.TakeDamage(damage) + ScanRules.Version;
    }

    [UFunction]
    public int ToggleDamage(int enable)
    {
        int previous = (int)Math.Round(DamageScale * 100);
        DamageScale = 1f;
        DamageEnabled = enable != 0;
        return previous;
    }

    [UFunction]
    public int QueryHealth()
    {
        return Health;
    }

    [UFunction]
    public int QueryBegins()
    {
        return State.Begins;
    }

    [UFunction]
    public int QueryTicks()
    {
        return State.Ticks;
    }

    [UFunction]
    public int QueryReloads()
    {
        return State.Reloads;
    }
}
