using Orbit.Bindings;
using Orbit.Contracts;
using Engine = Orbit.Bindings.Native.Engine;
using Saves = Orbit.Bindings.Native.Engine.UGameplayStatics;

namespace PowerShiftManaged;

[UClass]
public sealed partial class UShiftRecord : USaveGame
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int Runs { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int BestMs { get; set; }
}

public sealed partial class APowerRules
{
    [UFunction]
    public bool RecordChallenge(string profile, int milliseconds, out int runs, out int best)
    {
        runs = best = 0;
        if (milliseconds < 1 || profile.Length is 0 or > 64 || !profile.All(char.IsAsciiLetterOrDigit)) return false;
        string slot = "PowerShift_" + profile;
        var record = Saves.DoesSaveGameExist(World, slot, 0)
            ? Saves.LoadGameFromSlot(World, slot, 0)?.Target as UShiftRecord
            : World.NewObject<UShiftRecord>();
        if (record == null || record.Runs is < 0 or int.MaxValue || record.BestMs < 0) return false;
        record.Runs++;
        record.BestMs = record.BestMs == 0 ? milliseconds : Math.Min(record.BestMs, milliseconds);
        if (!Saves.SaveGameToSlot(World, new Engine.USaveGameProxy(record), slot, 0)) return false;
        runs = record.Runs;
        best = record.BestMs;
        return true;
    }
}
