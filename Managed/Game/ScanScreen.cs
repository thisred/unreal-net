using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Game;

public sealed class ScanScreen(OrbitPanel view, ScanState state) : IScanScreen
{
    private const uint Amber = 0xFFBD72;
    public int Version { get; } = ScanRules.Version;
    public ulong BindingSchema { get; } = OrbitPanel.Schema;

    public void Open()
    {
        view.Scan.OnClicked += Scan;
        view.Reset.OnClicked += Reset;
        Refresh();
    }

    private void Scan()
    {
        state.Samples++;
        state.Percent = ScanRules.Advance(state.Percent);
        Refresh();
    }

    private void Reset()
    {
        if (state.Target is { } target && target.IsValid())
        {
            target.Destroy();
        }
        state.Target = null;
        state.Samples = 0;
        state.Percent = 0;
        Refresh();
    }

    public void Refresh()
    {
        int percent = state.Percent;
        if (view.World is { } world)
        {
            UpdateTarget(world);
        }
        bool complete = percent == 100;
        uint color = complete ? Amber : ScanRules.Color;

        view.ModuleLabel.SetText($"MODULE   /   V{Version}");
        view.Sector.SetText(ScanRules.Sector);
        view.ResetLabel.SetText("Reset");
        view.SwapLabel.SetText(Version == 1 ? "Load V2 patch" : "Restore V1");
        view.Headline.SetText(complete ? "Signal acquired" : ScanRules.Title);
        view.CountLabel.SetText($"{state.Samples:00}");
        view.PercentLabel.SetText($"{percent}%");
        view.Signal.SetPercent(percent / 100f);
        view.Signal.SetFillColorAndOpacity(color);
        view.Sector.SetColorAndOpacity(color);
        view.Scan.SetBackgroundColor(color);
        view.ScanLabel.SetText(complete ? "Scan complete" : $"Scan   +{ScanRules.Gain}%");
        view.Scan.SetIsEnabled(!complete);

        view.Status.SetText(complete ? "Target located. Reset to scan again." :
            state.Samples == 0 ? "Ready to scan" : $"Tracking signal   /   {percent}%");
    }

    private void UpdateTarget(ActorWorld world)
    {
        var position = new FVector(state.Percent * 10.0 + 0.125, state.Samples * -2.5, 123.75);
        if (state.Target is not { } target || !target.IsValid())
        {
            state.Target = world.SpawnTargetPoint(position);
        }
        else if (!target.SetActorLocation(position))
        {
            throw new InvalidOperationException("The scan target could not move.");
        }
    }

    public void Dispose()
    {
        view.Scan.OnClicked -= Scan;
        view.Reset.OnClicked -= Reset;
    }
}
