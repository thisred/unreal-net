#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(Mandatory, ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(Mandatory, ParameterSetName = 'Test')] [switch] $Prepared
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject")) {
    throw 'Use a temporary PowerShiftManaged project under out/.'
}
$file = "$game/Managed/AShiftSubsystemsProbe.cs"
$source = @'
using System;
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

// World teardown can invalidate all native handles. Record stop callbacks inside this editor process only.
internal static class ShiftLifecycle
{
    public static void RecordStop(string kind)
    {
        const string key = "UNREALNET_TEST_SHIFT_SUBSYSTEM_STOPS";
        Environment.SetEnvironmentVariable(key, Environment.GetEnvironmentVariable(key) + kind,
            EnvironmentVariableTarget.Process);
    }
}

[UClass]
public sealed partial class AShiftSubsystemsProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int SubsystemStage { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UShiftWorldState? MapScope { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UShiftSessionState? SessionScope { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UShiftPlayerScope? PlayerScope { get; set; }

    public override void BeginPlay() => SubsystemStage = 1;

    [UFunction]
    public int AdvanceScopes(int amount)
    {
        var map = World.GetSubsystem<UShiftWorldState>();
        var session = World.GetSubsystem<UShiftSessionState>();
        var player = World.GetSubsystem<UShiftPlayerScope>();
        if (map == null || session == null || player == null) return -1;
        if (map != World.GetSubsystem<UShiftWorldState>() || session != World.GetSubsystem<UShiftSessionState>() ||
            player != World.GetSubsystem<UShiftPlayerScope>()) return -2;
        if (map.ScopeStarts != 1 || session.ScopeStarts != 1 || player.ScopeStarts != 1) return -3;
        if (SubsystemStage == 1)
        {
            if (MapScope != null || SessionScope != null || PlayerScope != null) return -4;
            try
            {
                World.NewObject<UShiftWorldState>();
                return -5;
            }
            catch (InvalidOperationException) { }
            MapScope = map;
            SessionScope = session;
            PlayerScope = player;
        }
        if (MapScope != map || SessionScope != session || PlayerScope != player) return -6;
        SubsystemStage++;
        return map.AddUnits(amount) + session.AddUnits(amount) + player.AddUnits(amount);
    }
}
'@
$definition = @'

[UClass]
public sealed partial class __NAME__ : __BASE__
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int ScopeStarts { get; set; }
    [UProperty(__INITIAL__, BlueprintReadWrite = true)] public partial int StoredUnits { get; set; }

    public override void OnWorldStart() => ScopeStarts++;
    public override void OnWorldStop() => ShiftLifecycle.RecordStop("__KEY__");
    [UFunction] public int AddUnits(int amount) => StoredUnits += amount;
}
'@
foreach ($entry in 'UShiftWorldState UWorldSubsystem 10 W', 'UShiftSessionState UGameInstanceSubsystem 20 G',
    'UShiftPlayerScope ULocalPlayerSubsystem 30 P') {
    $name, $base, $initial, $key = $entry.Split(' ')
    $source += $definition.Replace('__NAME__', $name).Replace('__BASE__', $base).
        Replace('__INITIAL__', $initial).Replace('__KEY__', $key)
}
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($Prepared) {
    throw 'Run Test-ShiftSubsystems.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftSubsystems ShiftSubsystemsProbe ShiftSubsystems -Prepared:$Prepared
$mode = 'Native'
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe $mode
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode world, game instance and local player subsystems across a full PIE lifecycle in PIE. Reports are in $reports."
