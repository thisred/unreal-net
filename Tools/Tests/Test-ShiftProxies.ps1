#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(ParameterSetName = 'Clean')] [switch] $Clean,
    [Parameter(ParameterSetName = 'Test')] [switch] $Prepared,
    [Parameter(ParameterSetName = 'Scan')] [switch] $Scan
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject")) {
    throw 'Use a temporary PowerShiftManaged project under out/.'
}
$file = "$game/Managed/AShiftProxiesProbe.cs"
$source = @'
using System;
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[BlueprintProxy("/Game/PowerShift/Blueprints/BP_Calibration.BP_Calibration_C")]
public sealed partial class CalibrationProxy : BlueprintProxy
{
    [BlueprintMember] public partial float Reach { get; set; }
    [BlueprintMember] public partial int Flags { get; }
}

[BlueprintProxy("/Game/PowerShift/Blueprints/BP_Calibration.BP_Calibration_C")]
public sealed partial class InvalidCalibrationProxy : BlueprintProxy
{
    [BlueprintMember] public partial int Flags { get; set; }
}

[BlueprintProxy("/Game/PowerShift/Blueprints/BP_Rules.BP_Rules_C")]
public sealed partial class RulesProxy : BlueprintProxy
{
    [BlueprintMember("ExitCount")] public partial int Count { get; set; }
}

[BlueprintProxy("/Game/PowerShift/Blueprints/BP_Lift.BP_Lift_C")]
public sealed partial class LiftProxy : BlueprintProxy
{
    [BlueprintMember] public partial float Progress { get; set; }
    [BlueprintMember] public partial float OpenSeconds { get; set; }
    [BlueprintMember("Drive")]
    public partial float Move(float deltaSeconds, bool requested, bool occupied, bool restart);
}

[BlueprintProxy("/Game/PowerShift/Blueprints/BP_Lift.BP_Lift_C")]
public sealed partial class InvalidLiftProxy : BlueprintProxy
{
    [BlueprintMember] public partial int Progress { get; set; }
    [BlueprintMember] public partial int Drive(float deltaSeconds, bool requested, bool occupied, bool restart);
}

[BlueprintProxy("/Game/UnrealNet/Tests/BP_ShiftEcho.BP_ShiftEcho_C")]
public sealed partial class EchoProxy : BlueprintProxy
{
    [BlueprintMember] public partial int Cells { get; set; }
    [BlueprintMember] public partial int EchoPower(int units);
}

[UClass]
public abstract partial class AShiftDamageBase : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int HitCount { get; set; }
    public override float TakeDamage(float amount)
    {
        HitCount++;
        return base.TakeDamage(amount * .5f) + 1f;
    }
}

[UInterface]
public interface IShiftMeter
{
    [UFunction] void StartMeasuring();
    [UFunction] int MeasureCharge(int units);
    [UFunction] string DescribeCharge(string label, int count);
}

[UClass]
public sealed partial class AShiftSecondMeter : AActor, IShiftMeter
{
    [UFunction] public void StartMeasuring() { }
    [UFunction] public int MeasureCharge(int units) => units * 2;
    [UFunction] public string DescribeCharge(string label, int count) => label + ":" + count;
}

[UClass]
public sealed partial class AShiftProxiesProbe : AShiftDamageBase, IShiftMeter
{
    private int _multiplier;
    [UFunction] public void StartMeasuring() => _multiplier = 3;
    [UFunction] public int MeasureCharge(int units) => units * _multiplier;
    [UFunction] public string DescribeCharge(string label, int count) => label + "=" + count;
    public override float TakeDamage(float amount) => base.TakeDamage(amount) + .25f;
    [UProperty(0, BlueprintReadWrite = true)] public partial int ProxyStage { get; set; }

    public override void BeginPlay() => ProxyStage = 1;

    private static bool Denied(Action action)
    {
        try { action(); }
        catch (InvalidOperationException ex) when (ex is not ObjectDisposedException) { return true; }
        return false;
    }

    [UFunction]
    public int VerifyProxies(int value)
    {
        var lab = World.FindActorByTag("PowerShift.Lab");
        var rules = World.FindActorByTag("Shift.Proxies.Rules");
        var gate = World.FindActorByTag("Shift.Proxies.Lift");
        var graph = World.FindActorByTag("Shift.Proxies.Echo");
        if (lab == null || rules == null || gate == null || graph == null) return -1;
        ProxyStage = 2;
        try { _ = new LiftProxy(lab); return -2; }
        catch (InvalidCastException) { }

        var calibration = new CalibrationProxy(lab);
        var flags = calibration.Flags;
        if (calibration.Reach != 280f || !Denied(() => new InvalidCalibrationProxy(lab).Flags = flags ^ 1) ||
            calibration.Flags != flags) return -3;
        calibration.Reach = 321f;
        if (calibration.Reach != 321f) return -4;
        ProxyStage = 3;
        var logic = new RulesProxy(rules);
        logic.Count = value;
        if (logic.Count != value) return -5;

        ProxyStage = 4;
        var lift = new LiftProxy(gate);
        lift.OpenSeconds = .5f;
        lift.Progress = .25f;
        var wrong = new InvalidLiftProxy(gate);
        if (!Denied(() => wrong.Progress = 42) || !Denied(() => _ = wrong.Progress) ||
            !Denied(() => wrong.Drive(.25f, true, false, false)) || lift.Progress != .25f)
            return -6;
        ProxyStage = 5;
        if (lift.Move(.125f, true, false, false) != .5f || lift.Progress != .5f) return -7;

        ProxyStage = 6;
        var echo = new EchoProxy(graph);
        echo.Cells = value + 1;
        if (echo.Cells != value + 1 || echo.EchoPower(-7) != -7) return -8;
        ProxyStage = 7;
        return echo.EchoPower(echo.Cells);
    }
}
'@
if ($Scan) {
    if (!$Engine) { $Engine = & "$PSScriptRoot/../CLI/DefaultEngine.ps1" }
    $original = "$game/Content/PowerShift"
    $blueprints = @("$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
        "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
    $assetsBefore = (Get-FileHash -LiteralPath $blueprints).Hash
    & "$PSScriptRoot/../../unreal-net.ps1" blueprints $game -Engine $Engine
    if (Compare-Object $assetsBefore (Get-FileHash -LiteralPath $blueprints).Hash) { throw 'Scanning changed an asset.' }
    $generated = [IO.File]::ReadAllText("$game/Managed/UnrealNetBlueprints.g.cs")
    if ($generated -notmatch 'int @Flags \{ get; \}' -or $generated -notmatch 'float @Drive\(' -or
        $generated -notmatch 'int @ExitCount \{ get; set; \}') { throw 'Incomplete scanned proxies.' }
    $source = $source.Replace('using System;', "using System;`nusing Orbit.Blueprints.PowerShift.Blueprints;").
        Replace('new CalibrationProxy(', 'new BP_CalibrationProxy(').Replace('new LiftProxy(', 'new BP_LiftProxy(').
        Replace('new RulesProxy(', 'new BP_RulesProxy(').Replace('logic.Count', 'logic.ExitCount').Replace('lift.Move(', 'lift.Drive(').
        Replace('var flags = calibration.Flags;', @'
var flags = calibration.Flags;
        if (calibration.GateClass.Path != "/Game/PowerShift/Blueprints/BP_Lift.BP_Lift_C" ||
            calibration.RulesClass.Path != "/Game/PowerShift/Blueprints/BP_Rules.BP_Rules_C") return -9;
'@)
}
# The active dynamic class remains part of this disposable project's layout between probes.
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
    if ($Clean) {
        if ((Get-Item -LiteralPath $file).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Linked probe $file" }
        Remove-Item -LiteralPath $file
        return
    }
} elseif ($Clean) {
    return
} elseif ($Prepared) {
    throw 'Run this probe with -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftProxies ShiftProxiesProbe ShiftProxies -Prepared:$Prepared
$mode = if ($Prepared) { 'Native' } else { 'Dynamic' }
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
$temporary = "$game/Content/UnrealNet/Tests/BP_ShiftEcho.uasset"
if ([IO.File]::Exists($temporary)) { throw "Refusing to use $temporary." }
if ($Scan) {
    $watchFile = "$game/Content/UnrealNet/Tests/BP_OrbitWatchProbe.uasset"
    if (Test-Path -LiteralPath $watchFile) { throw "Refusing to use $watchFile." }
}
Invoke-PowerShiftProbe $mode -Watch:$Scan
if ($Scan) {
    $output = [IO.File]::ReadAllText("$game/Managed/UnrealNetBlueprints.g.cs")
    if ($output -cne $generated -or (Test-Path -LiteralPath $watchFile) -or
        !(Select-String -LiteralPath "$reports/$mode.log" -Quiet -Pattern 'Blueprint sync inspected 1 of (?:[2-9]|\d{2,}) assets\.')) {
        throw 'Expected incremental synchronization of just the saved Blueprint and restoration after deletion.'
    }
}
if ([IO.File]::Exists($temporary)) { throw "Unexpected asset on disk at $temporary." }
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode Blueprint proxies for Calibration, Rules, Lift and a K2 graph in PIE. Reports are in $reports."
