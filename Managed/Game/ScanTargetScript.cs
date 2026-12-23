using Orbit.Contracts;

namespace Orbit.Game;

public sealed class ScanTargetScript : ActorScript<ScanScriptState>
{
    public override void BeginPlay()
    {
        if (State.Playing || Owner.FindSceneComponent("SignalMesh") == null)
        {
            throw new InvalidOperationException("Expected a new scan target with a SignalMesh.");
        }
        State.Playing = true;
    }

    public override void Tick(float deltaSeconds)
    {
        State.Ticks++;
        State.Seconds += deltaSeconds;
    }

    public override void OnReload()
    {
        if (!State.Playing || !Owner.IsValid())
        {
            throw new InvalidOperationException("A scan script requires a live target on reload.");
        }
        State.Reloads++;
    }

    public override int OnEvent(string name, int value)
    {
        if (name == "Charge" && value >= 0)
        {
            State.Charge = (int)Math.Min(int.MaxValue, State.Charge + (long)value * ScanRules.ChargeMultiplier);
            return State.Charge;
        }
        return name == "QueryTicks" ? State.Ticks : -1;
    }

    public override void EndPlay(int reason)
    {
        State.Playing = false;
    }
}
