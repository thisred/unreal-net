#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(Mandatory, ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(Mandatory, ParameterSetName = 'Clean')] [switch] $Clean,
    [Parameter(Mandatory, ParameterSetName = 'Test')] [switch] $Prepared,
    [Parameter(ParameterSetName = 'Test')] [switch] $Capture
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject")) {
    throw 'Use a temporary PowerShiftManaged project under out/.'
}
$file = "$game/Managed/AShiftWidgetsProbe.cs"
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;
using UMG = Orbit.Bindings.UMG;
using NativeUI = Orbit.Bindings.Native.UMG;

namespace PowerShiftManaged;

[UClass]
public sealed partial class UShiftMeterModel : UMVVMViewModelBase
{
    [UProperty(0, VisibleInstanceOnly = true)] public partial int Points { get; set; }
    [UProperty(0f, VisibleInstanceOnly = true)] public partial float Charge { get; set; }
    [UProperty(false, VisibleInstanceOnly = true)] public partial bool CanSubmit { get; set; }
}

[UClass]
public sealed partial class UShiftDashboard : UCommonActivatableWidget
{
    [BindWidget] public partial UMG.UTextBlock Title { get; }
    [BindWidget] public partial UMG.UButton ActionButton { get; }
    [BindWidget] public partial UMG.UProgressBar Meter { get; }
    [BindWidget(Optional = true)] public partial UMG.UImage? OptionalIcon { get; }

    internal int Populate(int variant)
    {
        if ((OptionalIcon != null) != (variant == 1)) return -2;
        var anim = FindAnimation<NativeUI.UWidgetAnimationProxy>("Charge");
        var view = new NativeUI.UUserWidgetProxy(this);
        if (anim == null || anim.GetEndTime() <= 0 || PlayAnimation("Missing") || !PlayAnimation("Charge") ||
            !view.IsAnimationPlaying(anim)) return -11;
        view.StopAnimation(anim);
        if (view.IsAnimationPlaying(anim)) return -12;
        if (FindControl<NativeUI.UVerticalBoxProxy>("DashboardRoot")?.GetChildrenCount() != 3 + variant ||
            FindControl<NativeUI.UWidgetProxy>("Missing") != null) return -13;
        var list = CreateControl<NativeUI.UListViewProxy>("ResultsList");
        list.AddItem(Title);
        list.AddItem(Meter);
        if (list.GetNumItems() != 2 || list.GetIndexForItem(Meter) != 1) return -14;
        list.RemoveItem(Title);
        if (list.GetNumItems() != 1 || list.GetIndexForItem(Meter) != 0) return -15;
        list.ClearListItems();
        if (list.GetNumItems() != 0) return -16;
        ActivateWidget();
        if (!IsActivated()) return -17;
        var model = World.NewObject<UShiftMeterModel>();
        model.Charge = .25f;
        model.Bind(nameof(model.Points), Title);
        model.Bind(nameof(model.Charge), Meter);
        model.Bind(nameof(model.CanSubmit), ActionButton);
        if (Meter.GetPercent() != .25f || ActionButton.GetIsEnabled()) return -18;
        model.Points = 42;
        model.Charge = .375f;
        model.CanSubmit = true;
        if (Title.GetText() != "42" || !ActionButton.GetIsEnabled() || Meter.GetPercent() != .375f) return -19;
        model.CanSubmit = false;
        model.Unbind(nameof(model.Charge), Meter);
        model.Unbind(nameof(model.Points), Title);
        model.Unbind(nameof(model.CanSubmit), ActionButton);
        model.Charge = .75f;
        model.CanSubmit = true;
        Title.SetText("Power level");
        return Title.GetText() == "Power level" && !ActionButton.GetIsEnabled() && Meter.GetPercent() == .375f
            ? 10 + variant : -3;
    }

    [UFunction]
    public int ReadDashboard(int value) =>
        Title.GetText() == "UE ready" && ActionButton.GetIsEnabled() && Meter.GetPercent() == .625f ? value + 7 : -4;
}

[UClass]
public sealed partial class AShiftWidgetsProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int WidgetStage { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UShiftDashboard? Dashboard { get; set; }

    public override void BeginPlay() => WidgetStage = 1;
    [UProperty(BlueprintReadWrite = true)] public partial UPowerSummary? Report { get; set; }

    [UFunction]
    public int OpenReport(int value)
    {
        var panel = World.CreateWidget<UPowerSummary>();
        Report = panel;
        panel.Show();
        if (panel.ReplayRequested || !panel.IsInViewport()) return -1;
        try { panel.CreateRoot<NativeUI.UOverlayProxy>("SecondRoot"); return -2; }
        catch (InvalidOperationException) { }
        return value;
    }

    [UFunction]
    public int CloseReport(int value)
    {
        if (Report is not { ReplayRequested: true } panel) return -3;
        panel.Close();
        Report = null;
        return value;
    }

    [UFunction]
    public int ShowDashboard(int value)
    {
        if (Dashboard != null) return -1;
        var instance = World.CreateWidget<UShiftDashboard>(value == 0
            ? "/Game/UnrealNet/Tests/WBP_ShiftDashboard.WBP_ShiftDashboard_C"
            : "/Game/UnrealNet/Tests/WBP_ShiftIcon.WBP_ShiftIcon_C");
        Dashboard = instance;
        instance.AddToViewport();
        return Dashboard == instance && instance.IsInViewport() ? instance.Populate(value) : -6;
    }

    [UFunction]
    public int HideDashboard(int value)
    {
        if (Dashboard is not { } instance) return -5;
        instance.DeactivateWidget();
        if (instance.IsActivated()) return -20;
        instance.RemoveFromParent();
        Dashboard = null;
        return Dashboard == null && !instance.IsInViewport() ? value : -6;
    }
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
    if ($Clean) {
        if ((Get-Item -LiteralPath $file).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Linked fixture: $file" }
        Remove-Item -LiteralPath $file
        return
    }
} elseif ($Clean) {
    return
} elseif ($Prepared) {
    throw 'Run Test-ShiftWidgets.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftWidgets ShiftWidgetsProbe ShiftWidgets -Prepared:$Prepared
$mode = 'Native'
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
$temporary = @("$game/Content/UnrealNet/Tests/WBP_ShiftDashboard.uasset", "$game/Content/UnrealNet/Tests/WBP_ShiftIcon.uasset")
foreach ($path in $temporary) {
    if ([IO.File]::Exists($path)) { throw "Refusing to use $path." }
}
Invoke-PowerShiftProbe $mode -Capture:$Capture
if ($Capture -and ![IO.File]::Exists("$reports/$mode/Summary.png")) { throw 'Missing UMG capture.' }
foreach ($path in $temporary) {
    if ([IO.File]::Exists($path)) { throw "Unexpected asset on disk at $path." }
}
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode widget creation, required and optional bindings and viewport removal in PIE. Reports are in $reports."
