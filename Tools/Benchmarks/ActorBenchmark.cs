#if GAME_PATCH
using System.Diagnostics;
using Orbit.Bindings;

namespace PlayLab;

public sealed partial class APersistentPickup
{
    private bool _reuseMessage;
    private (string Label, int Count, string Message) _lastMessage;

    private string FormatExchangeMessage(string label, int count)
    {
        if (!_reuseMessage)
        {
            return label + "|" + count;
        }
        if (_lastMessage.Count != count || _lastMessage.Label != label)
        {
            _lastMessage = (label, count, label + "|" + count);
        }
        return _lastMessage.Message;
    }

    private void MeasureActors()
    {
        string actor = GetClassPath() switch
        {
            "/Game/UnrealNet/Generated/CS_PersistentPickup.CS_PersistentPickup_C" => "Parent",
            "/Game/UnrealNet/BP_PersistentPickup.BP_PersistentPickup_C" => "Child",
            _ => throw new InvalidOperationException("Unexpected pickup class.")
        };
        bool child = actor == "Child";
        int stack = StackCount;
        int reward = LastReward;
        int combined = stack + reward + ActivationCount + Granted;
        var offset = PickupOffset;
        string label = PickupLabel;
        const int accesses = 4096;
        const int calls = 512;
        const string sample = "拾取✓";
        var labels = new string[calls];
        var messages = new string[calls];
        for (int i = 0; i < calls; i++)
        {
            labels[i] = $"拾{(char)(0x4e00 + i)}✓";
            messages[i] = labels[i] + "|14";
        }
        int total = 0;
        double sum = 0;
        bool success = false;

        void RunExchange(string input, string expected, bool direct)
        {
            float amount = -0.5f;
            bool active = false;
            var position = new FVector(1, 2, 3);
            int count;
            string message;
            success = direct
                ? Exchange_Implementation(input, out count, ref amount, ref active, out message, ref position)
                : Exchange(input, out count, ref amount, ref active, out message, ref position);
            if (!success || count != 14 || amount != 2 || !active || message != expected ||
                position != new FVector(1.5, 2, 4))
            {
                throw new InvalidOperationException($"Unexpected Exchange result for {input}.");
            }
        }

        void Repeat(int _)
        {
            RunExchange(sample, "拾取✓|14", false);
        }

        void Change(int index)
        {
            RunExchange(labels[index], messages[index], false);
        }

        (string Name, int Operations, Action<int> Run, Func<bool> Verify)[] cases =
        [
            ("IntRead", accesses, _ => total += StackCount, () => total == accesses * stack),
            ("IntWrite", accesses, i => StackCount = i, () => StackCount == accesses - 1),
            ("IntIncrement", accesses, _ => StackCount++, () => StackCount == stack + accesses),
            ("FourReads", accesses, _ => total += StackCount + LastReward + ActivationCount + Granted,
                () => total == combined * accesses),
            ("VectorRead", accesses, _ => sum += PickupOffset.X, () => sum == accesses * offset.X),
            ("VectorWrite", accesses, i => PickupOffset = new FVector(i, 0.5, -1),
                () => PickupOffset == new FVector(accesses - 1, 0.5, -1)),
            ("StringRead", accesses, _ => total += PickupLabel.Length, () => total == accesses * label.Length),
            ("StringWrite", accesses, i => PickupLabel = (i & 1) == 0 ? "背包✓" : sample, () => PickupLabel == sample),
            ("AdjustReward", calls, i => total += AdjustReward(i),
                () => total == calls * (calls - 1 + (child ? 5 : 0))),
            ("ScaleScore", calls, _ => sum += ScaleScore(2.5f, true), () => sum == calls * (child ? 10.5 : 10)),
            ("GetOffset", calls, _ => sum += GetOffset().X, () => sum == calls * 16777217.125),
            ("ExchangeDirect", calls, _ => RunExchange(sample, "拾取✓|14", true), () => success),
            ("Exchange", calls, Repeat, () => success),
            ("ExchangeChanging", calls, Change, () => success),
            ("ExchangeCached", calls, Repeat, () => success),
            ("ExchangeCachedChanging", calls, Change, () => success),
            ("OnReward", calls, i => OnReward(i), () => LastReward == (child ? calls - 1 + 200 : reward))
        ];
        var rows = new List<string>();
        try
        {
            for (int round = 0; round <= 9; round++)
            {
                for (int step = 0; step < cases.Length; step++)
                {
                    var scenario = cases[(step + round) % cases.Length];
                    StackCount = stack;
                    LastReward = reward;
                    PickupOffset = offset;
                    PickupLabel = label;
                    total = 0;
                    sum = 0;
                    _reuseMessage = scenario.Name is "ExchangeCached" or "ExchangeCachedChanging";
                    if (scenario.Name == "ExchangeCached")
                    {
                        FormatExchangeMessage(sample, 14);
                    }
                    long before = GC.GetAllocatedBytesForCurrentThread();
                    long start = Stopwatch.GetTimestamp();
                    for (int i = 0; i < scenario.Operations; i++)
                    {
                        scenario.Run(i);
                    }
                    long ticks = Stopwatch.GetTimestamp() - start;
                    long bytes = GC.GetAllocatedBytesForCurrentThread() - before;
                    if (!scenario.Verify())
                    {
                        throw new InvalidOperationException($"Incorrect {actor} result for {scenario.Name}.");
                    }
                    if (round > 0)
                    {
                        double ns = ticks * 1_000_000_000.0 / Stopwatch.Frequency / scenario.Operations;
                        double allocated = (double)bytes / scenario.Operations;
                        rows.Add(FormattableString.Invariant(
                            $"{Environment.ProcessId},{actor},{scenario.Name},{round},{scenario.Operations},{ns:F4},{allocated:F4}"));
                    }
                }
            }
        }
        finally
        {
            _reuseMessage = false;
            _lastMessage = default;
            StackCount = stack;
            LastReward = reward;
            PickupOffset = offset;
            PickupLabel = label;
        }
        string folder = Path.GetDirectoryName(typeof(ActorWorld).Assembly.Location)!;
        string path = Path.Combine(folder, "..", $"Actors-{Environment.ProcessId}.csv");
        if (!File.Exists(path))
        {
            rows.Insert(0, "Process,Actor,Scenario,Round,Operations,NanosecondsPerOp,ManagedBytesPerOp");
        }
        File.AppendAllLines(path, rows);
    }
}
#endif
