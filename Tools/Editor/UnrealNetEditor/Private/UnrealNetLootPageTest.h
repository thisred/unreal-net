#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrbitScriptBuffer.h"
#include "UObject/UnrealType.h"

namespace UnrealNetLootPageTest
{
inline bool CheckInvalidElementRequests(const FMapProperty* Map, void* Address, const TArray<uint8>& Original,
                                        FString& Error)
{
    constexpr int32 Capacity = 65536;
    constexpr int32 Header = 2 * sizeof(int32);
    constexpr int32 KeySize = 1 + sizeof(int32);
    TArray<uint8> Packet;
    Packet.SetNumZeroed(Capacity);
    auto Send = [&](int32 Op, int32 Size, bool bWrite, bool bNested = false)
    {
        FMemory::Memcpy(Packet.GetData(), &Op, sizeof(Op));
        FMemory::Memcpy(Packet.GetData() + sizeof(Op), &Size, sizeof(Size));
        if (bNested)
            return FOrbitScriptBuffer::TransferNestedElement(Map, Address, Packet.GetData(), Packet.Num(), bWrite);
        return FOrbitScriptBuffer::TransferElement(Map, Address, Packet.GetData(), Packet.Num(), bWrite);
    };
    const uint8* Key = Original.GetData() + sizeof(int32);
    uint8* Body = Packet.GetData() + Header;
    FMemory::Memcpy(Body, Key, KeySize);
    const int32 Length = Send(3, KeySize, false);
    if (Length <= 1 || Length >= Capacity - Header - KeySize || Packet[0] != 10)
    {
        Error = TEXT("Could not read one tagged CatalogById value.");
        return false;
    }
    FMemory::Memmove(Body + KeySize, Packet.GetData(), Length);
    FMemory::Memcpy(Body, Key, KeySize);
    auto Reject = [&](int32 Op, int32 Size, bool bWrite, bool bNested = false)
    {
        TArray<uint8> Current;
        if (Send(Op, Size, bWrite, bNested) >= 0 || !FOrbitScriptBuffer::EncodeContainer(Map, Address, Current) ||
            Current != Original)
        {
            Error = FString::Printf(TEXT("CatalogById accepted or applied invalid op=%d size=%d write=%d."), Op, Size,
                                    int32(bWrite));
            return false;
        }
        return true;
    };
    if (!Reject(6, KeySize, false) || !Reject(3, KeySize, true) || !Reject(6, KeySize + 1, true) ||
        !Reject(6, -1, true) || !Reject(6, Capacity, true))
        return false;
    // A new key would expose an insertion made before the entire value was validated.
    Body[1] ^= 0x40;
    if (!Reject(4, KeySize + Length - 1, true) || !Reject(7, KeySize + Length + 1, true))
        return false;
    Body[0] = 0xff;
    if (!Reject(7, KeySize + Length, true))
        return false;

    // CatalogById.At(key).Ids.RemoveAt(0): the second field in FItemStack is Ids.
    constexpr int32 Member = 2 + KeySize;
    constexpr uint8 Tail[]{1, 1, 0, 0, 0, 6, 0, 0, 0, 0};
    constexpr int32 Size = Member + sizeof(Tail);
    Body[0] = 2;
    Body[1] = 2;
    FMemory::Memcpy(Body + 2, Key, KeySize);
    FMemory::Memcpy(Body + Member, Tail, sizeof(Tail));
    if (!Reject(6, Size, false, true) || !Reject(6, Size + 1, true, true) || !Reject(6, Size - 1, true, true) ||
        !Reject(6, Member + 2, true, true))
        return false;
    Body[Member + 1] = 0xff;
    if (!Reject(6, Size, true, true))
        return false;
    Body[Member + 1] = 1;
    Body[0] = 33;
    if (!Reject(6, Size, true, true))
        return false;
    Body[0] = 0;
    return Reject(6, Size, true, true);
}

inline bool CheckInvalidMaps(AActor* Actor, FString& Error)
{
    const auto* Map = FindFProperty<FMapProperty>(Actor->GetClass(), TEXT("CatalogById"));
    void* Address = Map ? Map->ContainerPtrToValuePtr<void>(Actor) : nullptr;
    TArray<uint8> Original;
    constexpr int32 Header = sizeof(int32);
    constexpr int32 KeyEnd = Header + 1 + sizeof(int32);
    if (!Map || !FOrbitScriptBuffer::EncodeContainer(Map, Address, Original) || Original.Num() <= KeyEnd ||
        Original[0] != 2 || !FOrbitScriptBuffer::DecodeContainer(Map, Original, Address))
    {
        Error = TEXT("Expected two valid encoded CatalogById entries.");
        return false;
    }
    auto Reject = [&](const TArray<uint8>& Packet, const TCHAR* Reason)
    {
        TArray<uint8> Current;
        if (FOrbitScriptBuffer::DecodeContainer(Map, Packet, Address) ||
            !FOrbitScriptBuffer::EncodeContainer(Map, Address, Current) || Current != Original)
        {
            Error = FString::Printf(TEXT("CatalogById accepted or partially applied %s."), Reason);
            return false;
        }
        return true;
    };
    // Wire layout is a little-endian count followed by tagged pairs. Change the first key to expose partial writes.
    TArray<uint8> Changed = Original;
    Changed[Header + 1] ^= 0x40;
    TArray<uint8> Broken = Changed;
    Broken.Pop();
    if (!Reject(Broken, TEXT("a truncated value")))
        return false;
    Broken = Changed;
    Broken[0] = 4;
    Broken.Append(Changed.GetData() + Header, Changed.Num() - Header);
    if (!Reject(Broken, TEXT("duplicate keys")))
        return false;
    Broken = Changed;
    Broken.Add(0);
    if (!Reject(Broken, TEXT("trailing bytes")))
        return false;
    Broken = Changed;
    Broken[Header] = 0xff;
    return Reject(Broken, TEXT("an invalid key tag")) && CheckInvalidElementRequests(Map, Address, Original, Error);
}

inline bool ExtendSource(FString& Source)
{
    const TCHAR* NestedChecks = TEXT(R"CS(    private static bool RejectMissingPath(Action visit)
    {
        try
        {
            visit();
            return false;
        }
        catch (KeyNotFoundException)
        {
            return true;
        }
    }

    private bool CheckNestedInventory(int n)
    {
        var inventory = StoredInventoryLive;
        var ids = inventory.Current.Ids;
        var counts = inventory.Counts;
        var flags = inventory.Flags;
        ids.Add(n);
        if (ids.Count != 4 || !ids.TryGet(3, out int last) || last != n || !ids.TrySet(3, -n) ||
            StoredInventory.Current.Ids[3] != -n || !ids.RemoveAt(3) || ids.TrySet(3, 0) ||
            !counts.TryAdd(0, n) || counts.TryAdd(0, -n) || !counts.TryGetValue(0, out int value) ||
            value != n || !counts.TryUpdate(0, -n) || StoredInventory.Counts[0] != -n ||
            !counts.Remove(0) || counts.ContainsKey(0) || !flags.Add(0) || flags.Add(0) ||
            flags.TryReplace(0, -7) || !flags.Contains(0) || !flags.TryReplace(0, int.MinValue) ||
            !StoredInventory.Flags.Contains(int.MinValue) || !flags.Remove(int.MinValue) || flags.Remove(0))
        {
            return false;
        }
        return MatchesState(StoredInventory, n, GameEntry.Revision == 1);
    }

    private bool CheckNestedPage(int n)
    {
        var page = CatalogPageLive;
        var entries = page.Entries;
        var indexed = page.Indexed;
        var first = entries.At(0).Ids;
        var selected = indexed.At(-7).Ids;
        if (first[0] != 200 + n || selected[0] != 300 + n || page.Stocks.At(-7).Current.Ids[0] != 600 + n ||
            CatalogByIdLive.At(-7).Ids[0] != 400 + n ||
            CatalogByTierLive.At(ELootTier.Rare).Ids[0] != 500 + n || BackpackLive.At(0).Ids[0] != n)
        {
            return false;
        }
        for (int i = 0; i < 32; i++)
        {
            entries.Add(MakeStack(i));
            if (!indexed.TryAdd(i, MakeStack(-i)))
            {
                return false;
            }
        }
        first.Add(1234);
        selected.Set(1, 5678);
        var snapshot = CatalogPage;
        if (snapshot.Entries.Length != 34 || snapshot.Indexed.Count != 34 ||
            snapshot.Entries[0].Ids[3] != 1234 || snapshot.Indexed[-7].Ids[1] != 5678 ||
            !MatchesStack(snapshot.Entries[1], -n) || !MatchesStack(snapshot.Indexed[42], -300 - n) ||
            !entries.TrySet(0, MakeStack(n)) || first[0] != n || first.Count != 3 ||
            !indexed.TryUpdate(-7, MakeStack(-n)) || selected[0] != -n ||
            !RejectInvalidElement(() => indexed.Set(-7, MakeStack(n) with { Weight = float.NaN })) ||
            !MatchesStack(indexed[-7], -n))
        {
            return false;
        }

        var tail = entries.At(entries.Count - 1).Ids;
        if (!entries.RemoveAt(0) || first[0] != -n || !RejectMissingPath(() => tail.Add(1)) ||
            !indexed.Remove(-7) || !RejectMissingPath(() => selected.Set(0, 1)) ||
            !RejectMissingPath(() => { _ = selected.Count; }) || indexed.ContainsKey(-7) ||
            !indexed.TryAdd(-7, MakeStack(n)) || selected[0] != n || !MatchesStack(entries[32], 31))
        {
            return false;
        }
        CatalogPage = new FLootPage { Entries = [MakeStack(101)], Indexed = new() { [-7] = MakeStack(102) } };
        return first[0] == 101 && selected[0] == 102 && !selected.TryGet(3, out _) &&
            selected.TrySet(0, 103) && CatalogPage.Indexed[-7].Ids[0] == 103 && first[0] == 101;
    }

)CS");
    const TCHAR* LiveChecks = TEXT(R"CS(    private static bool RejectInvalidElement(Action write)
    {
        try
        {
            write();
            return false;
        }
        catch (ArgumentException)
        {
            return true;
        }
    }

    private bool CheckLiveMaps(int n)
    {
        var items = CatalogByIdLive;
        var sample = MakeStack(n);
        if (items.Count != 2 || !items.ContainsKey(-7) || items.TryGetValue(0, out _) ||
            items.TryUpdate(0, sample) || items.Remove(0) || !items.TryAdd(0, sample) ||
            items.TryAdd(0, MakeStack(-n)) || !items.TryGetValue(0, out var copy) || !MatchesStack(copy, n))
        {
            return false;
        }
        copy.Ids[0] = -n;
        if (!MatchesStack(items[0], n) || !items.TryUpdate(0, MakeStack(-n)) ||
            !MatchesStack(CatalogById[0], -n) || !items.Remove(0) || items.Remove(0))
        {
            return false;
        }
        items[int.MinValue] = sample;
        items[int.MinValue] = MakeStack(-n);
        if (!RejectInvalidElement(() => items.TryUpdate(int.MinValue, sample with { Weight = float.NaN })) ||
            !MatchesStack(items[int.MinValue], -n) || items.Count != 3)
        {
            return false;
        }

        var scores = CatalogScoresLive;
        var tiers = CatalogByTierLive;
        return scores["金币✓"] == n && scores.TryAdd("道具Box", 0) && !scores.TryAdd("道具BOX", 1) &&
            scores.TryUpdate("道具box", -n) && CatalogScores["道具Box"] == -n && scores.Remove("道具BOX") &&
            RejectInvalidElement(() => scores.TryAdd("坏\0键", 1)) && scores.Count == 2 &&
            MatchesStack(tiers[ELootTier.Epic], -n) && tiers.TryUpdate(ELootTier.Rare, sample) &&
            MatchesStack(CatalogByTier[ELootTier.Rare], n) && tiers.Remove(ELootTier.Epic) &&
            RejectInvalidElement(() => tiers.TryAdd((ELootTier)17, sample)) && tiers.Count == 1;
    }

    private bool CheckLiveIntegers(int n)
    {
        var counts = ItemCountsLive;
        var flags = ItemFlagsLive;
        var ids = PickupIdsLive;
        if (!counts.TryAdd(0, 0) || counts.TryAdd(0, n) || !counts.TryGetValue(0, out int zero) || zero != 0 ||
            !counts.TryUpdate(0, n) || ItemCounts[0] != n || !counts.Remove(0) || counts.ContainsKey(0) ||
            !flags.Add(0) || flags.Add(0) || flags.TryReplace(0, -7) || !flags.Contains(0) ||
            !flags.TryReplace(0, int.MinValue) || !ItemFlags.Contains(int.MinValue) ||
            !flags.Remove(int.MinValue) || flags.Remove(int.MinValue))
        {
            return false;
        }
        ids.Add(n);
        ids[1] = -1;
        return ids.Count == 4 && ids.TryGet(3, out int last) && last == n && ids.RemoveAt(0) &&
            PickupIds is [-1, 42, var value] && value == n;
    }

    private bool CheckLiveArrays(int n)
    {
        var bag = BackpackLive;
        int size = bag.Count;
        bag.Add(MakeStack(n + 1));
        if (!bag.TryGet(size, out var item) || !MatchesStack(item, n + 1) || !bag.TrySet(size, MakeStack(-n)) ||
            bag.TryGet(-1, out _) || bag.TrySet(bag.Count, item) || bag.RemoveAt(-1) || bag.RemoveAt(bag.Count) ||
            !RejectInvalidElement(() => bag.TrySet(size, item with { Label = "坏\0值" })) ||
            !MatchesStack(bag[size], -n) || !bag.RemoveAt(0) || bag.Count != size ||
            !MatchesStack(Backpack[size - 1], -n))
        {
            return false;
        }
        var assets = CatalogAssetsLive;
        CatalogAssets = [];
        assets.Add(null);
        assets.Add(GetLevel());
        return assets.Count == 2 && assets.TryGet(0, out var empty) && empty == null &&
            MatchesPickup(this, assets[1]) && assets.TrySet(0, GetLevel()) && assets.RemoveAt(1) &&
            MatchesPickup(this, CatalogAssets[0]);
    }

    private bool CheckLiveObjects()
    {
        var sources = CatalogSourcesLive;
        var links = CatalogLinksLive;
        CatalogSources = [];
        CatalogLinks = [];
        return sources.Add(this) && !sources.Add(this) && sources.Contains(this) && sources.Add(null) &&
            !sources.TryReplace(null, this) && sources.Count == 2 && sources.Remove(this) &&
            sources.TryReplace(null, this) && !sources.Contains(null) && CatalogSources.Contains(this) &&
            links.TryAdd("关卡", null) && links.TryGetValue("关卡", out var empty) && empty == null &&
            links.TryUpdate("关卡", GetLevel()) && MatchesPickup(this, links["关卡"]) &&
            links.Remove("关卡") && !links.TryGetValue("关卡", out _);
    }

    private int CheckLiveElements(int n)
    {
        var inventory = StoredInventory;
        var page = CatalogPage;
        var items = CatalogById;
        var scores = CatalogScores;
        var tiers = CatalogByTier;
        var counts = ItemCounts;
        var flags = ItemFlags;
        var ids = PickupIds;
        var bag = Backpack;
        var assets = CatalogAssets;
        var sources = CatalogSources;
        var links = CatalogLinks;
        try
        {
            if (!CheckNestedInventory(n))
            {
                return -6;
            }
            if (!CheckNestedPage(n))
            {
                return -7;
            }
            if (!CheckLiveMaps(n))
            {
                return -2;
            }
            if (!CheckLiveIntegers(n))
            {
                return -3;
            }
            if (!CheckLiveArrays(n))
            {
                return -4;
            }
            return CheckLiveObjects() ? 0 : -5;
        }
        finally
        {
            StoredInventory = inventory;
            CatalogPage = page;
            CatalogById = items;
            CatalogScores = scores;
            CatalogByTier = tiers;
            ItemCounts = counts;
            ItemFlags = flags;
            PickupIds = ids;
            Backpack = bag;
            CatalogAssets = assets;
            CatalogSources = sources;
            CatalogLinks = links;
        }
    }

)CS");
    const TCHAR* Declaration = TEXT(R"CS([UStruct]
public struct FLootPage
{
    public FLootPage()
    {
    }

    [UProperty] public FItemStack[] Entries { get; set; } = [];
    [UProperty] public Dictionary<int, FItemStack> Indexed { get; set; } = [];
    [UProperty] public Dictionary<int, FInventoryState> Stocks { get; set; } = [];
}

[UClass])CS");
    const TCHAR* Members = TEXT(R"CS(    [UProperty(BlueprintReadWrite = true)]
    public partial FLootPage CatalogPage { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial Dictionary<int, FItemStack> CatalogById { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial Dictionary<string, int> CatalogScores { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial Dictionary<ELootTier, FItemStack> CatalogByTier { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial UObject?[] CatalogAssets { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial HashSet<AActor?> CatalogSources { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial Dictionary<string, UObject?> CatalogLinks { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int PageResult { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int PageObserved { get; set; }

    private static bool MatchesIndex(Dictionary<int, FItemStack> index, int n)
    {
        return index.Count == 2 && index.TryGetValue(-7, out var a) && MatchesStack(a, n) &&
            index.TryGetValue(42, out var b) && MatchesStack(b, -n);
    }

    private static FInventoryState MakeStock(int n) =>
        new() { Current = MakeStack(n), Counts = CountsFor(n), Flags = FlagsFor(n) };

    private static bool MatchesStock(FInventoryState stock, int n) =>
        MatchesStack(stock.Current, n) && MatchesCounts(stock.Counts, n) && stock.Flags.SetEquals(FlagsFor(n));

    private static bool MatchesPage(FLootPage page, Dictionary<int, FItemStack> index,
        Dictionary<string, int> scores, Dictionary<ELootTier, FItemStack> tiers, int n)
    {
        return page.Entries is [var a, var b] && MatchesStack(a, 200 + n) && MatchesStack(b, -n) &&
            page.Stocks.Count == 2 && page.Stocks.TryGetValue(-7, out var first) && MatchesStock(first, 600 + n) &&
            page.Stocks.TryGetValue(42, out var second) && MatchesStock(second, -600 - n) &&
            MatchesIndex(page.Indexed, 300 + n) && MatchesIndex(index, 400 + n) &&
            scores.Count == 2 && scores.TryGetValue("金币✓", out int x) && x == n &&
            scores.TryGetValue("宝箱📦", out int y) && y == -n && tiers.Count == 2 &&
            tiers.TryGetValue(ELootTier.Rare, out var rare) && MatchesStack(rare, 500 + n) &&
            tiers.TryGetValue(ELootTier.Epic, out var epic) && MatchesStack(epic, -n);
    }

    private bool MatchesLinks(UObject?[] assets, HashSet<AActor?> actors, Dictionary<string, UObject?> links, bool linked)
    {
        if (!linked)
        {
            return assets.Length == 0 && actors.Count == 0 && links.Count == 0;
        }
        return assets is [var level, null] && actors.Count == 2 && actors.Contains(null) &&
            actors.Any(actor => MatchesPickup(actor, level)) && links.Count == 2 &&
            links.TryGetValue("关卡", out var asset) && MatchesPickup(this, asset) &&
            links.TryGetValue("空值", out var empty) && empty == null;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial Dictionary<ELootTier, FItemStack> ExchangePage(FLootPage prior,
        ref Dictionary<int, FItemStack> index, ref Dictionary<string, int> scores, out FLootPage updated);

    private Dictionary<ELootTier, FItemStack> ExchangePage_Implementation(FLootPage prior,
        ref Dictionary<int, FItemStack> index, ref Dictionary<string, int> scores, out FLootPage updated)
    {
        int n = PropertyResult;
        if (!MatchesPage(prior, index, scores, CatalogByTier, n - GameEntry.Revision))
        {
            updated = new FLootPage();
            return [];
        }
        updated = new FLootPage
        {
            Entries = [MakeStack(200 + n), MakeStack(-n)],
            Indexed = new() { [-7] = MakeStack(300 + n), [42] = MakeStack(-300 - n) },
            Stocks = new() { [-7] = MakeStock(600 + n), [42] = MakeStock(-600 - n) }
        };
        index = new() { [-7] = MakeStack(400 + n), [42] = MakeStack(-400 - n) };
        scores = new() { ["金币✓"] = n, ["宝箱📦"] = -n };
        return new() { [ELootTier.Rare] = MakeStack(500 + n), [ELootTier.Epic] = MakeStack(-n) };
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial Dictionary<string, UObject?> ExchangeLinks(UObject?[] assets, ref HashSet<AActor?> actors,
        out UObject?[] updated);

    private Dictionary<string, UObject?> ExchangeLinks_Implementation(UObject?[] assets, ref HashSet<AActor?> actors,
        out UObject?[] updated)
    {
        bool linked = GameEntry.Revision == 1;
        if (!MatchesLinks(assets, actors, CatalogLinks, !linked))
        {
            updated = [null];
            return [];
        }
        actors = linked ? [this, null] : [];
        updated = linked ? [GetLevel(), null] : [];
        return linked ? new() { ["关卡"] = GetLevel(), ["空值"] = null } : [];
    }

    [UFunction(BlueprintImplementableEvent = true)]
    public partial void OnLootPage(FLootPage page, Dictionary<ELootTier, FItemStack> tiers,
        Dictionary<string, int> scores, HashSet<AActor?> actors);

    [UFunction]
    public void CaptureLootPage(FLootPage page, Dictionary<ELootTier, FItemStack> tiers,
        Dictionary<string, int> scores, HashSet<AActor?> actors)
    {
        PageObserved = MatchesPage(page, CatalogById, scores, tiers, PropertyResult) &&
            MatchesLinks(CatalogAssets, actors, CatalogLinks, GameEntry.Revision == 1)
            ? 1000 * GameEntry.Revision + page.Entries[0].Count : -1;
    }

    private int CheckLootPage()
    {
        var index = CatalogById;
        var scores = CatalogScores;
        var actors = CatalogSources;
        CatalogByTier = ExchangePage(CatalogPage, ref index, ref scores, out var page);
        CatalogLinks = ExchangeLinks(CatalogAssets, ref actors, out var assets);
        CatalogPage = page;
        CatalogById = index;
        CatalogScores = scores;
        CatalogSources = actors;
        CatalogAssets = assets;
        if (!MatchesPage(CatalogPage, CatalogById, CatalogScores, CatalogByTier, PropertyResult) ||
            !MatchesLinks(CatalogAssets, CatalogSources, CatalogLinks, GameEntry.Revision == 1))
        {
            return -1;
        }
        int result = CheckLiveElements(PropertyResult);
        if (result != 0)
        {
            return result;
        }
        OnLootPage(CatalogPage, CatalogByTier, CatalogScores, CatalogSources);
        return CatalogPage.Entries[0].Count;
    }

    private void ActivatePickup())CS");
    const FString Methods = FString(NestedChecks) + LiveChecks + Members;
    return Source.ReplaceInline(TEXT("[UClass]"), Declaration, ESearchCase::CaseSensitive) == 1 &&
           Source.ReplaceInline(TEXT("    private void ActivatePickup()"), *Methods, ESearchCase::CaseSensitive) == 1;
}
} // namespace UnrealNetLootPageTest

#endif
