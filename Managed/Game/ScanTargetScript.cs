using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Game;

[OrbitScript]
public sealed class ScanTargetScript : ActorScript<ScanScriptState>
{
    [OrbitProperty(100)]
    public int MaxCharge { get; private set; }

    [OrbitProperty(1f)]
    public float ChargeScale { get; private set; }

    [OrbitProperty(false)]
    public bool CanCharge { get; private set; }

    [OrbitProperty]
    public USceneComponent SignalSource { get; private set; } = null!;

    public override void BeginPlay()
    {
        if (State.Playing || !SignalSource.IsValid() || MaxCharge <= 0 || !float.IsFinite(ChargeScale) || ChargeScale < 0)
        {
            throw new InvalidOperationException("Invalid scan target settings.");
        }
        var volume = Owner.AddComponent<UBoxComponent>();
        UCameraComponent? camera = null;
        try
        {
            camera = Owner.AddComponent<UCameraComponent>();
            if (!camera.AttachTo(volume))
            {
                throw new InvalidOperationException("Could not attach the scan camera to the volume.");
            }
            ConfigureSensor(volume, camera);
            State.Volume = volume.Id;
            State.Camera = camera.Id;
            State.Playing = true;
        }
        catch
        {
            if (camera != null && camera.IsValid())
            {
                camera.DestroyComponent();
            }
            if (volume.IsValid())
            {
                volume.DestroyComponent();
            }
            throw;
        }
    }

    public override void Tick(float deltaSeconds)
    {
        State.Ticks++;
        State.Seconds += deltaSeconds;
    }

    public override void OnReload()
    {
        if (!State.Playing || !Owner.IsValid() || !SignalSource.IsValid())
        {
            throw new InvalidOperationException("A scan script requires a live target on reload.");
        }
        var volume = Owner.FindComponent<UBoxComponent>(State.Volume);
        var camera = Owner.FindComponent<UCameraComponent>(State.Camera);
        if (volume == null || camera == null || !ReferenceEquals(camera.GetAttachParent(), volume))
        {
            throw new InvalidOperationException("The original scan volume or camera is missing.");
        }
        State.Reloads++;
    }

    public override void OnReloadCommitted()
    {
        ConfigureSensor(Owner.FindComponent<UBoxComponent>(State.Volume)!,
            Owner.FindComponent<UCameraComponent>(State.Camera)!);
    }

    private static void ConfigureSensor(UBoxComponent volume, UCameraComponent camera)
    {
        volume.SetBoxExtent(ScanRules.ScanExtent);
        camera.SetFieldOfView(ScanRules.FieldOfView);
    }

    [OrbitFunction]
    public int Charge(int amount)
    {
        if (amount < 0)
        {
            return -1;
        }
        if (CanCharge)
        {
            double gain = Math.Round((double)amount * ChargeScale * ScanRules.ChargeMultiplier);
            State.Charge = (int)Math.Min(MaxCharge, State.Charge + gain);
        }
        return State.Charge;
    }

    [OrbitFunction]
    public int QueryLimit()
    {
        return MaxCharge;
    }

    [OrbitFunction]
    public int QueryHeight()
    {
        return (int)Math.Round(SignalSource.GetComponentLocation().Z * 100);
    }

    [OrbitFunction]
    public int QueryTicks()
    {
        return State.Ticks;
    }

    public override int OnEvent(string name, int value)
    {
        return name switch
        {
            nameof(Charge) => Charge(value),
            nameof(QueryTicks) => QueryTicks(),
            _ => -1
        };
    }

    public override void EndPlay(int reason)
    {
        State.Playing = false;
    }
}
