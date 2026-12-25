using Orbit.Bindings;
using Orbit.Bindings.Native.SlateCore;
using Orbit.Bindings.Native.UMG;
using Orbit.Contracts;

namespace PowerShiftManaged;

// This panel is built once per run. The widget tree and click delegate are owned by UE.
[UClass]
public sealed partial class UPowerSummary : UUserWidget
{
    [UProperty(false, BlueprintReadWrite = true)] public partial bool ReplayRequested { get; set; }

    private IDisposable? _click;

    [UFunction]
    public void RequestReplay() => ReplayRequested = true;

    internal void Show(string? record = null)
    {
        var root = CreateRoot<UOverlayProxy>("SummaryRoot");
        var card = CreateControl<UBorderProxy>("Report");
        var anchor = root.AddChildToOverlay(card)!;
        anchor.SetHorizontalAlignment(EHorizontalAlignment.HAlign_Center);
        anchor.SetVerticalAlignment(EVerticalAlignment.VAlign_Center);
        card.SetBrushColor(new FLinearColor(.008f, .025f, .04f, .97f));
        card.SetPadding(new FMargin { Left = 36, Right = 36, Top = 28, Bottom = 28 });
        var column = CreateControl<UVerticalBoxProxy>("Results");
        card.AddChild(column);

        void Label(string name, string value, float size, float bottom)
        {
            var label = CreateControl<UTextBlockProxy>(name);
            label.SetText(new FText(value));
            label.SetFontSize(size);
            column.AddChildToVerticalBox(label)!.SetPadding(new FMargin { Bottom = bottom });
        }

        Label("Kicker", "POWER SHIFT      /      03 OF 03", 12, 6);
        Label("Headline", "Calibration complete", 28, 20);
        if (record != null) Label("BestTime", record, 15, 14);
        var meter = CreateControl<UProgressBarProxy>("PowerMeter");
        meter.SetFillColorAndOpacity(new FLinearColor(.16f, 1, .75f));
        meter.SetPercent(1);
        column.AddChildToVerticalBox(meter)!.SetPadding(new FMargin { Bottom = 18 });
        void Result(string name, string caption, float bottom)
        {
            var row = CreateControl<UOverlayProxy>(name);
            var stage = CreateControl<UTextBlockProxy>(name + "Stage");
            stage.SetText(new FText(caption));
            stage.SetFontSize(14);
            row.AddChildToOverlay(stage)!.SetHorizontalAlignment(EHorizontalAlignment.HAlign_Left);
            var status = CreateControl<UTextBlockProxy>(name + "Status");
            status.SetText(new FText("ONLINE"));
            status.SetFontSize(12);
            var slot = row.AddChildToOverlay(status)!;
            slot.SetHorizontalAlignment(EHorizontalAlignment.HAlign_Right);
            slot.SetVerticalAlignment(EVerticalAlignment.VAlign_Center);
            column.AddChildToVerticalBox(row)!.SetPadding(new FMargin { Bottom = bottom });
        }

        Result("Sensor", "01     Orientation", 9);
        Result("Circuit", "02     Circuit", 9);
        Result("Weight", "03     Counterweight", 24);
        var replay = CreateControl<UButtonProxy>("Replay");
        replay.SetBackgroundColor(new FLinearColor(.015f, .33f, .26f, 1));
        var caption = CreateControl<UTextBlockProxy>("ReplayCaption");
        caption.SetText(new FText("Play again"));
        caption.SetFontSize(17);
        var buttonSlot = new UButtonSlotProxy((UObject)replay.AddChild(caption)!.Target);
        buttonSlot.SetPadding(new FMargin { Top = 8, Bottom = 8 });
        column.AddChildToVerticalBox(replay)!.SetPadding(new FMargin { Bottom = 14 });
        Label("Hints", "Hold R to replay       /       Esc to exit", 12, 0);
        _click = replay.SubscribeOnClicked(new(this, nameof(RequestReplay)));
        AddToViewport();
    }

    internal void Close()
    {
        _click?.Dispose();
        _click = null;
        RemoveFromParent();
    }
}
