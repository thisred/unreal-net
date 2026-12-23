using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Orbit.Bindings;

namespace Orbit.Host;

internal static class ReadbackProbe
{
    internal static void WriteRuntime(string evidence)
    {
        File.WriteAllLines(Path.Combine(evidence, "runtime.txt"),
        [
            $"framework={RuntimeInformation.FrameworkDescription}",
            $"rid={RuntimeInformation.RuntimeIdentifier}",
            $"pid={Environment.ProcessId}",
            $"compiled={RuntimeFeature.IsDynamicCodeCompiled}",
            $"supported={RuntimeFeature.IsDynamicCodeSupported}"
        ]);
    }

    internal static void VerifyUnloads(string evidence, List<WeakReference> retired)
    {
        for (int i = 0; i < 8 && retired.Any(reference => reference.IsAlive); i++)
        {
            GC.Collect();
            GC.WaitForPendingFinalizers();
        }
        int collected = retired.Count(reference => !reference.IsAlive);
        File.AppendAllText(Path.Combine(evidence, "unloads.csv"), $"{retired.Count},{collected}\n");
        if (collected != retired.Count)
        {
            throw new InvalidOperationException("Retired assembly context still reachable.");
        }
    }

    internal static void VerifyRejection(string evidence, WeakReference candidate)
    {
        for (int i = 0; i < 8 && candidate.IsAlive; i++)
        {
            GC.Collect();
            GC.WaitForPendingFinalizers();
        }
        if (candidate.IsAlive)
        {
            throw new InvalidOperationException("Rejected script module is still reachable.");
        }
        File.WriteAllText(Path.Combine(evidence, "rejected.txt"), "collected");
    }

    internal static void VerifyText(UTextBlock label)
    {
        foreach (string value in new[] { "", "信号接收 📡", new string('A', 256), new string('星', 320) })
        {
            label.SetText(value);
            if (label.GetText() != value)
            {
                throw new InvalidOperationException($"Text readback failed for {value.Length} UTF-16 code units.");
            }
        }
    }

    internal static void VerifyPanel(OrbitPanel view)
    {
        float value = view.Signal.GetPercent();
        string text = view.PercentLabel.GetText();
        if (text != $"{MathF.Round(value * 100)}%" || view.Scan.GetIsEnabled() != (value < 1))
        {
            throw new InvalidOperationException("Synchronous UMG readback failed.");
        }
    }
}
