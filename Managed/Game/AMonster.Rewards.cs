using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Game;

public sealed partial class AMonster
{
    [UFunction]
    public string ResolveLoot(string itemLabel, FVector weights, AActor? sourceActor, EMonsterStance mode,
        ref int quantity, out int[] rewards)
    {
        string label = RollLoot(itemLabel, weights, sourceActor, mode, 0.5f, true, ref quantity, out rewards);
        if (rewards.Length == 0 || !IsValid())
        {
            return label;
        }
        string display = DecorateLoot(label, quantity);
        if (string.IsNullOrEmpty(display))
        {
            display = label;
        }
        if (IsValid())
        {
            LootResolved(display, quantity, rewards);
        }
        return display;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial string RollLoot(string itemLabel, FVector weights, AActor? sourceActor, EMonsterStance mode,
        float scale, bool boosted, ref int quantity, out int[] rewards);

    private string RollLoot_Implementation(string itemLabel, FVector weights, AActor? sourceActor, EMonsterStance mode,
        float scale, bool boosted, ref int quantity, out int[] rewards)
    {
        rewards = [];
        if (sourceActor == null || !sourceActor.IsValid() || sourceActor.Id == Id ||
            mode != EMonsterStance.Alert || quantity < 0 || scale < 0)
        {
            return "";
        }
        double bonus = Math.Floor(quantity * (double)scale * (boosted ? ScanRules.Version : 1));
        double total = Math.Floor(weights.X) + Math.Floor(weights.Y) + Math.Floor(weights.Z) + bonus;
        string label = $"{itemLabel}/V{ScanRules.Version}";
        if (label.Length > MaxPropertyElements || Math.Min(weights.X, Math.Min(weights.Y, weights.Z)) < 0 || total > int.MaxValue)
        {
            return "";
        }
        rewards = [(int)weights.X, (int)weights.Y, (int)weights.Z, (int)bonus];
        quantity = (int)total;
        return label;
    }

    [UFunction(BlueprintImplementableEvent = true)]
    public partial string DecorateLoot(string label, int total);

    [UDelegate]
    public partial void LootResolved(string display, int total, int[] rewards);
}
