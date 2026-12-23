#if GAME_PATCH
using System.Diagnostics;
using Orbit.Bindings;

namespace PlayLab;

public sealed partial class APersistentPickup
{
    private void MeasureContainers()
    {
        if (GetClassPath() != "/Game/UnrealNet/Generated/CS_PersistentPickup.CS_PersistentPickup_C")
        {
            return;
        }

        var savedMap = CatalogById;
        var savedPage = CatalogPage;
        var rows = new List<string> { "Process,Scenario,Count,Round,Operations,MicrosecondsPerOp,ManagedBytesPerOp" };
        try
        {
            foreach (int size in new[] { 1, 64, 256 })
            {
                MeasureSize(size, rows);
            }
        }
        finally
        {
            CatalogPage = savedPage;
            CatalogById = savedMap;
        }
        string folder = Path.GetDirectoryName(typeof(ActorWorld).Assembly.Location)!;
        File.WriteAllLines(Path.Combine(folder, "..", $"Containers-{Environment.ProcessId}.csv"), rows);
    }

    private void MeasureSize(int size, List<string> rows)
    {
        FLootPage MakePage(int offset)
        {
            var items = Enumerable.Range(0, size).Select(i => new FItemStack
            {
                Count = offset + i,
                Weight = i * 0.25f,
                Label = "宝箱📦",
                Offset = new FVector(i, 10, 20),
                Ids = [i, -i],
                IsRare = (i & 1) == 0
            }).ToArray();
            return new FLootPage
            {
                Entries = items,
                Indexed = Enumerable.Range(0, size).ToDictionary(i => i, i => items[i])
            };
        }

        var first = MakePage(10);
        var second = MakePage(20);
        CatalogById = first.Indexed;
        CatalogPage = first;
        int last = size - 1;
        int iterations = size == 1 ? 512 : 2048 / size;
        string[] names = ["MapRead", "MapWrite", "PageRead", "PageWrite"];
        for (int round = 0; round <= 9; round++)
        {
            for (int step = 0; step < names.Length; step++)
            {
                int scenario = (step + round) % names.Length;
                int checksum = 0;
                long allocated = GC.GetAllocatedBytesForCurrentThread();
                long start = Stopwatch.GetTimestamp();
                for (int i = 0; i < iterations; i++)
                {
                    switch (scenario)
                    {
                        case 0:
                            checksum += CatalogById[last].Count;
                            break;
                        case 1:
                            CatalogById = (i & 1) == 0 ? first.Indexed : second.Indexed;
                            break;
                        case 2:
                            var page = CatalogPage;
                            checksum += page.Entries[last].Count + page.Indexed[last].Count;
                            break;
                        case 3:
                            CatalogPage = (i & 1) == 0 ? first : second;
                            break;
                    }
                }
                double elapsed = Stopwatch.GetElapsedTime(start).TotalMicroseconds;
                long bytes = GC.GetAllocatedBytesForCurrentThread() - allocated;
                int expected = iterations * (10 + last);
                if (checksum != (scenario == 0 ? expected : scenario == 2 ? 2 * expected : 0))
                {
                    throw new InvalidOperationException("Container read returned an unexpected item count.");
                }
                var map = CatalogById;
                var actual = CatalogPage;
                int mapCount = (scenario == 1 ? 20 : 10) + last;
                int pageCount = (scenario == 3 ? 20 : 10) + last;
                if (map.Count != size || map[last].Count != mapCount || map[last].Label != "宝箱📦" ||
                    actual.Entries.Length != size || actual.Indexed.Count != size ||
                    actual.Entries[last].Ids[1] != -last || actual.Entries[last].Count != pageCount ||
                    actual.Indexed[last].Count != pageCount)
                {
                    throw new InvalidOperationException("Container write changed item contents.");
                }
                if (scenario == 1)
                {
                    CatalogById = first.Indexed;
                }
                if (scenario == 3)
                {
                    CatalogPage = first;
                }
                if (round != 0)
                {
                    rows.Add(FormattableString.Invariant(
                        $"{Environment.ProcessId},{names[scenario]},{size},{round},{iterations},{elapsed / iterations:F4},{(double)bytes / iterations:F2}"));
                }
            }
        }
    }
}
#endif
