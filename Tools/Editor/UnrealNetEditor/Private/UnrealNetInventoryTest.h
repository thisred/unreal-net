#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"

namespace UnrealNetInventoryTest
{
inline bool ExtendSource(FString& Source)
{
    const TCHAR* Declaration = TEXT(R"CS([UStruct]
public struct FInventoryState
{
    public FInventoryState()
    {
    }

    [UProperty] public FItemStack Current { get; set; } = new();
    [UProperty] public ELootTier Tier { get; set; }
    [UProperty] public UObject? Asset { get; set; }
    [UProperty] public AActor? Source { get; set; }
    [UProperty] public Dictionary<int, int> Counts { get; set; } = [];
    [UProperty] public HashSet<int> Flags { get; set; } = [];
}

[UClass])CS");
    const TCHAR* Members = TEXT(R"CS(    [UProperty(BlueprintReadWrite = true)]
    public partial FInventoryState StoredInventory { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial Dictionary<int, int> ItemCounts { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial HashSet<int> ItemFlags { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int InventoryResult { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int InventoryObserved { get; set; }

    private static Dictionary<int, int> CountsFor(int n)
    {
        return new() { [-7] = n, [42] = -n };
    }

    private static HashSet<int> FlagsFor(int n)
    {
        return [n, -7, int.MaxValue];
    }

    private static bool MatchesCounts(Dictionary<int, int> counts, int n)
    {
        return counts.Count == 2 && counts.TryGetValue(-7, out int a) && a == n &&
            counts.TryGetValue(42, out int b) && b == -n;
    }

    private FInventoryState StateFor(int n, bool linked)
    {
        return new FInventoryState
        {
            Current = MakeStack(100 + n), Tier = linked ? ELootTier.Rare : ELootTier.Epic,
            Asset = linked ? GetLevel() : null, Source = linked ? this : null,
            Counts = CountsFor(n), Flags = FlagsFor(n)
        };
    }

    private bool MatchesState(FInventoryState state, int n, bool linked)
    {
        return MatchesStack(state.Current, 100 + n) && state.Tier == (linked ? ELootTier.Rare : ELootTier.Epic) &&
            (linked ? MatchesPickup(state.Source, state.Asset) : state.Source == null && state.Asset == null) &&
            MatchesCounts(state.Counts, n) && state.Flags.SetEquals(FlagsFor(n));
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial FInventoryState ExchangeState(FInventoryState incoming, ref FInventoryState held, out FInventoryState spare);

    private FInventoryState ExchangeState_Implementation(FInventoryState incoming, ref FInventoryState held, out FInventoryState spare)
    {
        spare = held;
        held = incoming;
        return StateFor(incoming.Current.Count - 100 + GameEntry.Revision, incoming.Source == null);
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial Dictionary<int, int> ExchangeCounts(Dictionary<int, int> incoming,
        ref Dictionary<int, int> held, out Dictionary<int, int> spare);

    private Dictionary<int, int> ExchangeCounts_Implementation(Dictionary<int, int> incoming,
        ref Dictionary<int, int> held, out Dictionary<int, int> spare)
    {
        spare = held;
        held = incoming;
        return CountsFor(incoming[-7] + GameEntry.Revision);
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial HashSet<int> ExchangeFlags(HashSet<int> incoming, ref HashSet<int> held, out HashSet<int> spare);

    private HashSet<int> ExchangeFlags_Implementation(HashSet<int> incoming, ref HashSet<int> held, out HashSet<int> spare)
    {
        spare = held;
        held = incoming;
        return FlagsFor(10 + PropertyResult);
    }

    [UFunction(BlueprintImplementableEvent = true)]
    public partial void OnInventory(FInventoryState payload, Dictionary<int, int> totals, HashSet<int> codes);

    [UFunction]
    public void CaptureInventory(FInventoryState payload, Dictionary<int, int> totals, HashSet<int> codes)
    {
        int n = PropertyResult;
        InventoryObserved = MatchesState(payload, n, GameEntry.Revision == 1) && MatchesCounts(totals, n + 10) &&
            codes.SetEquals(FlagsFor(n + 10)) ? 1000 * GameEntry.Revision + payload.Current.Count : -1;
    }

    private int CheckInventory()
    {
        int n = PropertyResult;
        int old = n - GameEntry.Revision;
        bool linked = GameEntry.Revision == 1;
        var state = StateFor(0, linked);
        var counts = CountsFor(0);
        var flags = FlagsFor(0);
        var next = ExchangeState(StoredInventory, ref state, out var oldState);
        var nextCounts = ExchangeCounts(ItemCounts, ref counts, out var oldCounts);
        var nextFlags = ExchangeFlags(ItemFlags, ref flags, out var oldFlags);
        if (!MatchesState(state, old, !linked) || !MatchesCounts(counts, old + 10) || !flags.SetEquals(FlagsFor(old + 10)) ||
            !MatchesState(oldState, 0, linked) || !MatchesCounts(oldCounts, 0) || !oldFlags.SetEquals(FlagsFor(0)))
        {
            return -1;
        }
        ItemCounts = [];
        ItemFlags = [];
        if (ItemCounts.Count != 0 || ItemFlags.Count != 0)
        {
            return -2;
        }
        StoredInventory = next;
        ItemCounts = nextCounts;
        ItemFlags = nextFlags;
        if (!MatchesState(StoredInventory, n, linked) || !MatchesCounts(ItemCounts, n + 10) ||
            !ItemFlags.SetEquals(FlagsFor(n + 10)))
        {
            return -3;
        }
        OnInventory(StoredInventory, ItemCounts, ItemFlags);
        return StoredInventory.Current.Count;
    }

    private void ActivatePickup())CS");
    return Source.ReplaceInline(TEXT("[UClass]"), Declaration, ESearchCase::CaseSensitive) == 1 &&
           Source.ReplaceInline(TEXT("    private void ActivatePickup()"), Members, ESearchCase::CaseSensitive) == 1;
}
} // namespace UnrealNetInventoryTest

#endif
