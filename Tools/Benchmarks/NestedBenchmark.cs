#if GAME_PATCH
using Orbit.Bindings;

namespace PlayLab;

public sealed partial class APersistentPickup
{
    private void MeasureNested()
    {
        if (GetClassPath() != "/Game/UnrealNet/Generated/CS_PersistentPickup.CS_PersistentPickup_C")
        {
            return;
        }

        var map = CatalogById;
        var page = CatalogPage;
        var inventory = StoredInventory;
        var rows = new List<string> { "Process,Scenario,Mode,Count,Round,Operations,MicrosecondsPerOp,ManagedBytesPerOp" };
        try
        {
            foreach (int size in new[] { 1, 64, 256 })
            {
                MeasureNestedAtSize(size, rows);
            }
        }
        finally
        {
            CatalogById = map;
            CatalogPage = page;
            StoredInventory = inventory;
        }
        string folder = Path.GetDirectoryName(typeof(ActorWorld).Assembly.Location)!;
        File.WriteAllLines(Path.Combine(folder, "..", $"Nested-{Environment.ProcessId}.csv"), rows);
    }

    private void MeasureNestedAtSize(int size, List<string> rows)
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
        CatalogPage = new FLootPage
        {
            Entries = items,
            Indexed = Enumerable.Range(0, size).ToDictionary(i => i, i => items[i])
        };
        var stack = original with { Ids = Enumerable.Range(0, size).ToArray() };
        StoredInventory = new FInventoryState { Current = stack, Flags = stack.Ids.ToHashSet() };
        CatalogById = new() { [key] = stack };

        OperationCase[] cases =
        [
            new("Map", live => live ? CatalogPageLive.Indexed.TryGetValue(key, out var a) && a.Count == original.Count
                                 : CatalogPage.Indexed.TryGetValue(key, out var b) && b.Count == original.Count,
                (live, reset) =>
                {
                    var item = reset ? original : changed;
                    if (live)
                    {
                        return CatalogPageLive.Indexed.TryUpdate(key, item);
                    }
                    var page = CatalogPage;
                    page.Indexed[key] = item;
                    CatalogPage = page;
                    return true;
                },
                live =>
                {
                    if (live)
                    {
                        return CatalogPageLive.Indexed.TryAdd(size, changed);
                    }
                    var page = CatalogPage;
                    bool added = page.Indexed.TryAdd(size, changed);
                    CatalogPage = page;
                    return added;
                },
                live =>
                {
                    if (live)
                    {
                        return CatalogPageLive.Indexed.Remove(size);
                    }
                    var page = CatalogPage;
                    bool removed = page.Indexed.Remove(size);
                    CatalogPage = page;
                    return removed;
                }),
            new("Array", live => (live ? CatalogPageLive.Entries[key] : CatalogPage.Entries[key]).Count == original.Count,
                (live, reset) =>
                {
                    var item = reset ? original : changed;
                    if (live)
                    {
                        return CatalogPageLive.Entries.TrySet(key, item);
                    }
                    var page = CatalogPage;
                    page.Entries[key] = item;
                    CatalogPage = page;
                    return true;
                },
                live =>
                {
                    if (live)
                    {
                        CatalogPageLive.Entries.Add(changed);
                    }
                    else
                    {
                        var page = CatalogPage;
                        page.Entries = [.. page.Entries, changed];
                        CatalogPage = page;
                    }
                    return true;
                },
                live =>
                {
                    if (live)
                    {
                        return CatalogPageLive.Entries.RemoveAt(size);
                    }
                    var page = CatalogPage;
                    page.Entries = page.Entries[..^1];
                    CatalogPage = page;
                    return true;
                }),
            new("Set", live => live ? StoredInventoryLive.Flags.Contains(key) : StoredInventory.Flags.Contains(key),
                (live, reset) =>
                {
                    int from = reset ? -1 : key;
                    int to = reset ? key : -1;
                    if (live)
                    {
                        return StoredInventoryLive.Flags.TryReplace(from, to);
                    }
                    var inventory = StoredInventory;
                    bool updated = inventory.Flags.Remove(from) && inventory.Flags.Add(to);
                    StoredInventory = inventory;
                    return updated;
                },
                live =>
                {
                    if (live)
                    {
                        return StoredInventoryLive.Flags.Add(size);
                    }
                    var inventory = StoredInventory;
                    bool added = inventory.Flags.Add(size);
                    StoredInventory = inventory;
                    return added;
                },
                live =>
                {
                    if (live)
                    {
                        return StoredInventoryLive.Flags.Remove(size);
                    }
                    var inventory = StoredInventory;
                    bool removed = inventory.Flags.Remove(size);
                    StoredInventory = inventory;
                    return removed;
                }),
            IdOperations("Current", size, key, key, () => StoredInventoryLive.Current.Ids,
                () => StoredInventory, inventory => inventory.Current.Ids,
                (inventory, ids) =>
                {
                    inventory.Current = inventory.Current with { Ids = ids };
                    StoredInventory = inventory;
                }),
            IdOperations("Deep", 2, 0, key, () => CatalogPageLive.Indexed.At(key).Ids,
                () => CatalogPage, page => page.Indexed[key].Ids,
                (page, ids) =>
                {
                    page.Indexed[key] = page.Indexed[key] with { Ids = ids };
                    CatalogPage = page;
                }),
            // Compare with the previous SDK's best available API: read and update just one map entry.
            IdOperations("Item", size, key, key, () => CatalogByIdLive.At(key).Ids,
                () => CatalogByIdLive[key], item => item.Ids,
                (item, ids) => CatalogByIdLive.Set(key, item with { Ids = ids }))
        ];

        MeasureOperations(size, rows, cases, () =>
        {
            var page = CatalogPage;
            var inventory = StoredInventory;
            var item = CatalogByIdLive[key];
            return page.Entries.Length == size && page.Indexed.Count == size && !page.Indexed.ContainsKey(size) &&
                page.Entries[key].Count == original.Count && page.Indexed[key].Count == original.Count &&
                page.Indexed[key].Ids.SequenceEqual(original.Ids) && inventory.Flags.SetEquals(stack.Ids) &&
                inventory.Current.Ids.SequenceEqual(stack.Ids) && item.Ids.SequenceEqual(stack.Ids);
        });
    }

    private static OperationCase IdOperations<T>(string name, int length, int index, int expected,
        Func<LiveArray<int, ScriptContainers.Integer>> open, Func<T> read, Func<T, int[]> get, Action<T, int[]> write)
    {
        return new OperationCase(name, live => (live ? open()[index] : get(read())[index]) == expected,
            (live, reset) =>
            {
                int value = reset ? expected : -1;
                if (live)
                {
                    return open().TrySet(index, value);
                }
                var snapshot = read();
                var ids = get(snapshot);
                ids[index] = value;
                write(snapshot, ids);
                return true;
            },
            live =>
            {
                if (live)
                {
                    open().Add(-1);
                }
                else
                {
                    var snapshot = read();
                    write(snapshot, [.. get(snapshot), -1]);
                }
                return true;
            },
            live =>
            {
                if (live)
                {
                    return open().RemoveAt(length);
                }
                var snapshot = read();
                write(snapshot, get(snapshot)[..^1]);
                return true;
            });
    }
}
#endif
