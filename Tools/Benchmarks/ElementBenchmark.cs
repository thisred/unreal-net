#if GAME_PATCH
using Orbit.Bindings;

namespace PlayLab;

public sealed partial class APersistentPickup
{
    private void MeasureElements()
    {
        if (GetClassPath() != "/Game/UnrealNet/Generated/CS_PersistentPickup.CS_PersistentPickup_C")
        {
            return;
        }

        var map = CatalogById;
        var array = Backpack;
        var set = ItemFlags;
        var rows = new List<string> { "Process,Scenario,Mode,Count,Round,Operations,MicrosecondsPerOp,ManagedBytesPerOp" };
        try
        {
            foreach (int size in new[] { 1, 64, 256 })
            {
                MeasureElementsAtSize(size, rows);
            }
        }
        finally
        {
            CatalogById = map;
            Backpack = array;
            ItemFlags = set;
        }
        string folder = Path.GetDirectoryName(typeof(ActorWorld).Assembly.Location)!;
        File.WriteAllLines(Path.Combine(folder, "..", $"Elements-{Environment.ProcessId}.csv"), rows);
    }

    private void MeasureElementsAtSize(int size, List<string> rows)
    {
        var items = Enumerable.Range(0, size).Select(i => new FItemStack
        {
            Count = i + 1,
            Weight = i * 0.25f,
            Label = "宝箱📦",
            Offset = new FVector(i, 10, 20),
            Ids = [i, -i],
            IsRare = (i & 1) == 0
        }).ToArray();
        int key = size / 2;
        var original = items[key];
        var changed = original with { Count = -original.Count };
        CatalogById = Enumerable.Range(0, size).ToDictionary(i => i, i => items[i]);
        Backpack = items;
        ItemFlags = Enumerable.Range(0, size).ToHashSet();

        // Each pair returns to the original state. Capture add and remove separately, including both transfers
        // for snapshot mutations. Pre-create all input values, delegates and closures outside the timed loops.
        OperationCase[] cases =
        [
            new("Map", live => live ? CatalogByIdLive.TryGetValue(key, out var a) && a.Count == original.Count
                                 : CatalogById.TryGetValue(key, out var b) && b.Count == original.Count,
                (live, reset) =>
                {
                    var item = reset ? original : changed;
                    if (live)
                    {
                        return CatalogByIdLive.TryUpdate(key, item);
                    }
                    var map = CatalogById;
                    map[key] = item;
                    CatalogById = map;
                    return true;
                },
                live =>
                {
                    if (live)
                    {
                        return CatalogByIdLive.TryAdd(size, changed);
                    }
                    var map = CatalogById;
                    bool added = map.TryAdd(size, changed);
                    CatalogById = map;
                    return added;
                },
                live =>
                {
                    if (live)
                    {
                        return CatalogByIdLive.Remove(size);
                    }
                    var map = CatalogById;
                    bool removed = map.Remove(size);
                    CatalogById = map;
                    return removed;
                }),
            new("Array", live => (live ? BackpackLive[key] : Backpack[key]).Count == original.Count,
                (live, reset) =>
                {
                    var item = reset ? original : changed;
                    if (live)
                    {
                        return BackpackLive.TrySet(key, item);
                    }
                    var array = Backpack;
                    array[key] = item;
                    Backpack = array;
                    return true;
                },
                live =>
                {
                    if (live)
                    {
                        BackpackLive.Add(changed);
                    }
                    else
                    {
                        Backpack = [.. Backpack, changed];
                    }
                    return true;
                },
                live =>
                {
                    if (live)
                    {
                        return BackpackLive.RemoveAt(size);
                    }
                    Backpack = Backpack[..^1];
                    return true;
                }),
            new("Set", live => live ? ItemFlagsLive.Contains(key) : ItemFlags.Contains(key),
                (live, reset) =>
                {
                    int from = reset ? -1 : key;
                    int to = reset ? key : -1;
                    if (live)
                    {
                        return ItemFlagsLive.TryReplace(from, to);
                    }
                    var set = ItemFlags;
                    bool updated = set.Remove(from) && set.Add(to);
                    ItemFlags = set;
                    return updated;
                },
                live =>
                {
                    if (live)
                    {
                        return ItemFlagsLive.Add(size);
                    }
                    var set = ItemFlags;
                    bool added = set.Add(size);
                    ItemFlags = set;
                    return added;
                },
                live =>
                {
                    if (live)
                    {
                        return ItemFlagsLive.Remove(size);
                    }
                    var set = ItemFlags;
                    bool removed = set.Remove(size);
                    ItemFlags = set;
                    return removed;
                })
        ];

        MeasureOperations(size, rows, cases, () =>
            CatalogById.Count == size && Backpack.Length == size && ItemFlags.Count == size &&
            !CatalogById.ContainsKey(size) && !ItemFlags.Contains(size) &&
            Backpack[key].Ids[0] == key && CatalogById[key].Label == "宝箱📦");
    }
}
#endif
