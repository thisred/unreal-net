#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrbitScriptBuffer.h"
#include "UObject/UnrealType.h"

namespace UnrealNetLootPageTest
{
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
    return Reject(Broken, TEXT("an invalid key tag"));
}

inline bool ExtendSource(FString& Source)
{
    const TCHAR* Declaration = TEXT(R"CS([UStruct]
public struct FLootPage
{
    public FLootPage()
    {
    }

    [UProperty] public FItemStack[] Entries { get; set; } = [];
    [UProperty] public Dictionary<int, FItemStack> Indexed { get; set; } = [];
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

    private static bool MatchesPage(FLootPage page, Dictionary<int, FItemStack> index,
        Dictionary<string, int> scores, Dictionary<ELootTier, FItemStack> tiers, int n)
    {
        return page.Entries is [var a, var b] && MatchesStack(a, 200 + n) && MatchesStack(b, -n) &&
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
            Indexed = new() { [-7] = MakeStack(300 + n), [42] = MakeStack(-300 - n) }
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
        OnLootPage(CatalogPage, CatalogByTier, CatalogScores, CatalogSources);
        return CatalogPage.Entries[0].Count;
    }

    private void ActivatePickup())CS");
    return Source.ReplaceInline(TEXT("[UClass]"), Declaration, ESearchCase::CaseSensitive) == 1 &&
           Source.ReplaceInline(TEXT("    private void ActivatePickup()"), Members, ESearchCase::CaseSensitive) == 1;
}
} // namespace UnrealNetLootPageTest

#endif
