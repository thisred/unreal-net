using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

// Each gate actually moves its own native scene root through UnrealBindings.
// The reflected fields belong to the same UE actor across hot reloads.
[UClass]
public sealed partial class APowerGate : AActor
{
    [UProperty(.55f, BlueprintReadWrite = true)]
    public partial float OpenSeconds { get; set; }
    [UProperty(.55f, BlueprintReadWrite = true)]
    public partial float CloseSeconds { get; set; }
    [UProperty(0f, BlueprintReadWrite = true)]
    public partial float Progress { get; set; }
    [UProperty(false, BlueprintReadWrite = true)] public partial bool Rising { get; set; }

    [UFunction]
    public float UpdateMotor(float deltaSeconds, bool requested, bool locker, bool restart,
        FVector playerPosition, FVector cratePosition, out int direction)
    {
        var origin = GetActorLocation();
        bool Occupied(FVector p) => Math.Abs(p.X - origin.X) < (locker ? 148 : 85)
            && Math.Abs(p.Y - origin.Y) < (locker ? 85 : 167);
        float previous = Progress;
        float next = Drive(deltaSeconds, requested, Occupied(playerPosition) || Occupied(cratePosition), restart);
        bool opening = next > previous;
        direction = !restart && previous != next && Rising != opening ? (opening ? 1 : -1) : 0;
        bool rising = !restart && (opening || next >= 1);
        if (Rising != rising) Rising = rising;
        return next;
    }

    [UFunction]
    public float Drive(float deltaSeconds, bool requested, bool occupied, bool restart)
    {
        float previous = Progress;
        bool raise = requested || (occupied && previous > 0);
        float duration = Math.Max(.1f, raise ? OpenSeconds : CloseSeconds);
        float next = restart ? 0 : Math.Clamp(previous + (raise ? 1 : -1) * deltaSeconds / duration, 0, 1);
        if (previous == next) return next;

        var p = GetActorLocation();
        float z = 268 * next * next * (3 - 2 * next);
        if (!SetActorLocation(new FVector(p.X, p.Y, z)))
            throw new InvalidOperationException("The gate root rejected its new position.");
        Progress = next;
        return next;
    }
}
