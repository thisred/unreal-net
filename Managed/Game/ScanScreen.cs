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
        state.Samples = 0;
        state.Percent = 0;
        Refresh();
    }

    public void Refresh()
    {
        int percent = state.Percent;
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

    public void Dispose()
    {
        view.Scan.OnClicked -= Scan;
        view.Reset.OnClicked -= Reset;
    }
}
