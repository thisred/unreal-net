#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [switch] $ReopenOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

# This is an already-prepared copy. The probe must first appear in C# after UHT has finished.
$game = (Get-Item -LiteralPath $Project).FullName
$uproject = "$game/PowerShiftManaged.uproject"
if ($game -notmatch '[/\\]out[/\\]' -or !(Test-Path -LiteralPath $uproject -PathType Leaf)) {
    throw 'Use a prepared temporary PowerShiftManaged project under out/.'
}
if (!$Engine) { $Engine = & "$PSScriptRoot/../CLI/DefaultEngine.ps1" }
$editor = "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
$plugin = "$game/Plugins/OrbitBridge"
$header = "$plugin/Source/OrbitBridge/Public/OrbitScriptTypes.h"
$native = @($header, "$plugin/Binaries/Win64/UnrealEditor-OrbitBridge.dll",
    "$plugin/Binaries/Win64/UnrealEditor-UnrealNetEditor.dll")
$hashes = (Get-FileHash -LiteralPath $native).Hash
if (![IO.File]::Exists($editor) -or [IO.File]::ReadAllText($header).Contains('ADefaultsProbe')) {
    throw 'Expected an available UE editor and no native ADefaultsProbe.'
}
$file = "$game/Managed/ADefaultsProbe.cs"
$assets = "$game/Content/UnrealNet"
$snapshot = "$assets/Generated/CS_DefaultsProbe.json"
$saved = @($file, $snapshot, "$assets/Generated/CS_DefaultsProbe.uasset", "$assets/BP_DefaultsProbe.uasset",
    "$assets/Tests/PowerShiftDefaults.umap")
$reports = "$game/out/PowerShift-$([guid]::NewGuid().ToString('N'))"
[void][IO.Directory]::CreateDirectory($reports)

function Invoke-PowerShiftTest([string] $Mode) {
    $test = 'UnrealNet.Editor.PowerShift'
    $report = "$reports/$Mode"
    $flags = @($uproject, '-unattended', '-nop4', '-nosound', '-NullRHI', '-NoSplash', '-NoAutoSave', '-NoLiveCoding',
        "-ExecCmds=Automation RunTests $test", '-TestExit=Automation Test Queue Empty', "-ReportExportPath=$report",
        '-stdout', '-FullStdOutLogOutput', "-UnrealNetPowerShift=$Mode")
    & $editor @flags *> "$report.log"
    if ($LASTEXITCODE -or ![IO.File]::Exists("$report/index.json")) { throw "Editor did not complete. Inspect $report.log." }
    $results = Get-Content -LiteralPath "$report/index.json" -Raw | ConvertFrom-Json
    $run = @($results.tests | Where-Object fullTestPath -EQ $test)
    if ($run.Count -ne 1 -or $run[0].state -ne 'Success' -or $run[0].errors -or $run[0].warnings -or
        $run[0].entries.event.message -cnotcontains "Verified PowerShift $Mode.") {
        throw "PowerShift $Mode failed. Inspect $report.log."
    }
    if (Compare-Object $hashes (Get-FileHash -LiteralPath $native).Hash) {
        throw "A native module or UHT header changed during PowerShift $Mode."
    }
}

if (!$ReopenOnly) {
    foreach ($path in $saved) {
        if (Test-Path -LiteralPath $path) { throw "Refusing to overwrite the existing probe: $path" }
    }
    $source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass]
[ActorDefaults(RootName = "FacilityRoot", Tags = new[] { "Lab.Probe", "Probe.Static" }, TickGroup = ScriptTickGroup.PrePhysics)]
public sealed class ADefaultsProbe : AActor
{
    [DefaultComponent] public USceneComponent ProbeMarker { get; private set; } = null!;
}
'@
    [IO.File]::WriteAllText($file, $source)
    Invoke-PowerShiftTest Actor
}

$actor = (Get-Content -LiteralPath $snapshot -Raw | ConvertFrom-Json).actors[0]
$published = $actor.actorDefaults
if ($actor.managedName -cne 'PowerShiftManaged.ADefaultsProbe' -or
    $published.rootName -cne 'FacilityRoot' -or $published.tickGroup -cne 'PostPhysics' -or
    ($published.tags -join ',') -cne 'Lab.Changed,Probe.Static') {
    throw "Incorrect defaults saved in $snapshot."
}
$before = (Get-FileHash -LiteralPath $saved).Hash
Invoke-PowerShiftTest ActorReopen
if (Compare-Object $before (Get-FileHash -LiteralPath $saved).Hash) { throw 'Reopening modified the saved probe.' }
Write-Host "Verified PowerShift actor defaults and cold reopen. Reports: $reports"
