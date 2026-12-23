#if GAME_PATCH
using System.Diagnostics;

namespace PlayLab;

public sealed partial class APersistentPickup
{
    private readonly record struct OperationCase(string Name, Func<bool, bool> Read, Func<bool, bool, bool> Update,
        Func<bool, bool> Add, Func<bool, bool> Remove);

    private static void MeasureOperations(int size, List<string> rows, OperationCase[] cases, Func<bool> validate)
    {
        int iterations = size == 1 ? 512 : 4096 / size;
        for (int round = 0; round <= 9; round++)
        {
            for (int step = 0; step < cases.Length; step++)
            {
                var scenario = cases[(step + round) % cases.Length];
                for (int pass = 0; pass < 2; pass++)
                {
                    bool live = ((pass + round + step) & 1) == 0;
                    string mode = live ? "Live" : "Snapshot";
                    ElementTiming read = default, update = default, add = default, remove = default;
                    for (int i = 0; i < iterations; i++)
                    {
                        read.Start();
                        read.Stop(scenario.Read(live));
                        add.Start();
                        add.Stop(scenario.Add(live));
                        remove.Start();
                        remove.Stop(scenario.Remove(live));
                    }
                    for (int i = 0; i < iterations; i++)
                    {
                        update.Start();
                        update.Stop(scenario.Update(live, (i & 1) != 0));
                    }

                    if (!scenario.Read(!live) || !validate())
                    {
                        throw new InvalidOperationException($"Inconsistent {mode} data after {scenario.Name}.");
                    }
                    if (round == 0)
                    {
                        continue;
                    }
                    read.Record(rows, scenario.Name + "Read", mode, size, round, iterations);
                    update.Record(rows, scenario.Name + "Update", mode, size, round, iterations);
                    add.Record(rows, scenario.Name + "Add", mode, size, round, iterations);
                    remove.Record(rows, scenario.Name + "Remove", mode, size, round, iterations);
                }
            }
        }
    }

    private struct ElementTiming
    {
        private long _start;
        private long _allocated;
        private long _ticks;
        private long _bytes;

        internal void Start()
        {
            _allocated = GC.GetAllocatedBytesForCurrentThread();
            _start = Stopwatch.GetTimestamp();
        }

        internal void Stop(bool success)
        {
            _ticks += Stopwatch.GetTimestamp() - _start;
            _bytes += GC.GetAllocatedBytesForCurrentThread() - _allocated;
            if (!success)
            {
                throw new InvalidOperationException("Unexpected container operation result.");
            }
        }

        internal void Record(List<string> rows, string scenario, string mode, int size, int round, int iterations)
        {
            double microseconds = _ticks * 1_000_000.0 / Stopwatch.Frequency / iterations;
            rows.Add(FormattableString.Invariant(
                $"{Environment.ProcessId},{scenario},{mode},{size},{round},{iterations},{microseconds:F5},{(double)_bytes / iterations:F2}"));
        }
    }
}
#endif
