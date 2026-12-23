using Orbit.Bindings;
using Orbit.Contracts;

namespace FirstGame;

[UClass]
public sealed partial class AFirstGameBeacon : AActor
{
    [UProperty(0, BlueprintReadWrite = true)]
    public partial int DistanceMoved { get; set; }

    public override void BeginPlay()
    {
        _ = AdvanceAsync("BeginPlay");
    }

    public override void OnReload()
    {
        _ = AdvanceAsync("OnReload");
    }

    private async Task AdvanceAsync(string phase)
    {
        string log = Path.Combine(Path.GetDirectoryName(typeof(ActorWorld).Assembly.Location)!, "..", "Beacon.csv");
        try
        {
            ulong start = World.FrameNumber;
            await World.NextFrameAsync();
            var before = GetActorLocation();
            int step = GameEntry.Revision == 1 ? 10 : 25;
            if (!SetActorLocation(new FVector(before.X + step, before.Y, before.Z)))
            {
                throw new InvalidOperationException("UE rejected the move.");
            }
            DistanceMoved += step;
            var after = GetActorLocation();
            File.AppendAllText(log, FormattableString.Invariant(
                $"{Environment.ProcessId},{phase},{GameEntry.Revision},{Id},{GetClassPath()},{start},{World.FrameNumber},{before.X},{after.X},{DistanceMoved}\n"));
        }
        catch (OperationCanceledException)
        {
            return;
        }
        catch (Exception ex)
        {
            File.AppendAllText(log, $"Error,{ex}\n");
        }
    }
}
