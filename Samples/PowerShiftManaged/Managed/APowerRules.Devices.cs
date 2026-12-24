using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

public sealed partial class APowerRules
{
    // UE retains the spawned actors and loaded assets across native GC and game DLL swaps.
    [UProperty(BlueprintReadWrite = true)] public partial AActor?[] Motors { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial Dictionary<string, UObject?> Samples { get; set; }

    private AActor?[]? _motors;
    private Dictionary<string, UObject?>? _samples;
    private static readonly int[] GateFlags = [AutoDoor, Powered2, Plate, Powered3];

    [UFunction]
    public int BuildLab(float lightScale, string gateBlueprint)
        => BuildDevices(lightScale, gateBlueprint.Length == 0 ? null : World.LoadActorClass(gateBlueprint));

    internal int BuildDevices(float lightScale, ActorClass? type)
    {
        int batches = BuildArchitecture(lightScale);
        if (batches <= 0) return 0;
        if (Motors.Length == GateFlags.Length) return batches;

        var sounds = new Dictionary<string, UObject?>();
        foreach (string key in new[] { "GateUp", "GateDown", "Switch", "PlateOn", "PlateOff", "Land", "Grab", "Complete" })
            sounds[key] = World.Load<USoundBase>("/Game/PowerShift/Audio/" + key);
        Samples = _samples = sounds;

        var lab = World.FindActorByTag("PowerShift.Lab")!;
        var motors = new AActor?[GateFlags.Length];
        var panels = new USceneComponent[GateFlags.Length];
        int attached = 0;
        try
        {
            for (int i = 0; i < motors.Length; i++)
            {
                var panel = panels[i] = lab.FindComponentByTag<USceneComponent>($"PowerShift.Gate.{i}")
                    ?? throw new InvalidOperationException($"Missing gate {i}.");
                var origin = panel.GetComponentLocation();
                var actor = motors[i] = type == null ? World.SpawnActor<APowerGate>(origin) : World.SpawnActor(type, origin);
                var motor = actor.GetScript<APowerGate>() ?? throw new InvalidOperationException("Missing gate script.");
                if (!panel.AttachTo(actor.GetRootComponent()!, EAttachmentRule.KeepWorld))
                    throw new InvalidOperationException($"Cannot attach gate {i}.");
                attached++;
                if (i == 2) motor.OpenSeconds = .40f;
            }
            Motors = _motors = motors;
            return batches;
        }
        catch
        {
            for (int i = 0; i < attached; i++) panels[i].AttachTo(lab.GetRootComponent()!, EAttachmentRule.KeepWorld);
            foreach (var actor in motors)
                if (actor?.IsValid() == true) actor.Destroy();
            throw;
        }
    }

    private void Sound(string key, float pitch = 1)
    {
        _samples ??= Samples;
        if (_samples.TryGetValue(key, out var value) && value is USoundBase clip)
            World.PlaySound2D(clip, .63f, pitch, owner: this);
    }

    private void UpdateDevices(float dt, APawn pawn, UStaticMeshComponent crate, int inputs, int previous, int next)
    {
        bool reset = (inputs & Reset) != 0;
        int delta = previous ^ next;
        if (reset)
        {
            int x = (next & Third) != 0 ? 2920 : (next & Second) != 0 ? 1620 : 120;
            var player = pawn.GetScript<AShiftPlayer>() ?? throw new InvalidOperationException("Missing player script.");
            player.ResetView(new FVector(x, 0, 2));
        }
        if ((inputs & (Lost | Reset)) == 0 && (delta & Carrying) != 0)
            Sound((next & Carrying) != 0 ? "Grab" : "Land");

        _motors ??= Motors;
        var playerPosition = pawn.GetActorLocation();
        var cratePosition = crate.GetComponentLocation();
        for (int i = 0; i < GateFlags.Length; i++)
        {
            var gate = _motors[i]?.GetScript<APowerGate>() ?? throw new InvalidOperationException($"Missing gate {i}.");
            gate.UpdateMotor(dt, (next & GateFlags[i]) != 0, i == 3, reset, playerPosition, cratePosition, out int direction);
            if (direction != 0)
                Sound(direction > 0 ? "GateUp" : "GateDown", direction > 0 && i == 2 ? 1.25f : 1);
        }
        if (!reset)
        {
            if ((delta & next & (Latch2 | Latch3)) != 0) Sound("Switch");
            if ((delta & Plate) != 0) Sound((next & Plate) != 0 ? "PlateOn" : "PlateOff");
            if ((delta & next & Weighted) != 0) Sound("Switch", 1.38f);
            if ((delta & next & Finished) != 0) Sound("Complete");
        }
        if ((delta & Finished) != 0 && pawn.GetController() is APlayerController controller)
        {
            bool finished = (next & Finished) != 0;
            controller.SetIgnoreMoveInput(finished);
            controller.SetIgnoreLookInput(finished);
        }
    }
}
