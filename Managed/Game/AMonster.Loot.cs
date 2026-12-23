using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Game;

[UEnum]
public enum EMonsterStance : byte
{
    Idle,
    Alert,
    Defending
}

public sealed partial class AMonster
{
    [UProperty(BlueprintReadWrite = true)]
    public partial string LootLabel { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial FVector LootOffset { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial int[] LootCounts { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial AActor? LootSource { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial EMonsterStance Stance { get; set; }

    [UDelegate]
    public partial void LootChanged(int total);

    [UFunction]
    public int CollectLoot(int bonus)
    {
        var source = LootSource;
        if (source == null || source.Id == Id || !source.IsValid() || Stance != EMonsterStance.Alert || bonus < 0)
        {
            return -1;
        }
        long reward = (long)bonus * ScanRules.Version;
        int[] counts = LootCounts;
        string label = $"{LootLabel}/V{ScanRules.Version}";
        long total = counts.Sum(static count => (long)count) + reward;
        if (label.Length > MaxPropertyElements || counts.Length >= MaxPropertyElements ||
            reward > int.MaxValue || total is < 0 or > int.MaxValue)
        {
            return -1;
        }
        var offset = LootOffset;
        LootLabel = label;
        LootOffset = offset with { Z = offset.Z + bonus };
        LootCounts = [.. counts, (int)reward];
        LootSource = this;
        Stance = EMonsterStance.Defending;
        LootChanged((int)total);
        return (int)total;
    }
}
