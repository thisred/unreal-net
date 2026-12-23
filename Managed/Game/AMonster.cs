using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Game;

[UClass]
public sealed class AMonster : AActor<MonsterState>
{
    [UProperty(100)]
    public int MaxHealth { get; private set; }

    public override void BeginPlay()
    {
        if (!IsValid() || MaxHealth <= 0)
        {
            throw new InvalidOperationException("Expected a live monster with positive MaxHealth.");
        }
        State.Begins++;
        State.Health = MaxHealth;
    }

    public override void Tick(float deltaSeconds)
    {
        State.Ticks++;
    }

    public override void OnReload()
    {
        if (!IsValid() || State.Begins != 1 || State.Health > MaxHealth)
        {
            throw new InvalidOperationException("Cannot restore this monster.");
        }
        State.Reloads++;
    }

    [UFunction]
    public int Hit(int damage)
    {
        if (damage < 0)
        {
            return -1;
        }
        State.Health = (int)Math.Max(0L, State.Health - (long)damage * ScanRules.DamageMultiplier);
        return State.Health;
    }

    [UFunction]
    public int QueryHealth()
    {
        return State.Health;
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
