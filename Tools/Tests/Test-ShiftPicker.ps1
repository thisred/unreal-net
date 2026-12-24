#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [switch] $ReopenOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftPicker ShiftPickerProbe ShiftPickerDefaults

function Get-PickerGuids([string] $Mode) {
    $results = Get-Content -LiteralPath "$reports/$Mode/index.json" -Raw | ConvertFrom-Json
    $messages = @($results.tests.entries.event.message -cmatch '^Picker GUIDs [0-9A-Fa-f]{96}$')
    if ($messages.Count -ne 1) { throw "Missing variable GUIDs in $Mode." }
    $messages[0]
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
public sealed partial class AShiftPickerProbe : AActor
{
    [ActorClassProperty(typeof(APowerRules))]
    public ActorClass? RulesClass { get; private set; }

    [ActorClassProperty(typeof(APowerGate))]
    public ActorClass? GateClass { get; private set; }

    [ActorClassProperty]
    public ActorClass? AnyClass { get; private set; }

    // NEXT: [UProperty(37, BlueprintReadWrite = true)] public partial int PickerRevision { get; set; }
}
'@
    [IO.File]::WriteAllText($file, $source)
    Invoke-PowerShiftProbe Picker
}

$actor = (Get-Content -LiteralPath $snapshot -Raw | ConvertFrom-Json).actors[0]
$pickers = $actor.actorClasses
$expected = @{ RulesClass = 'PowerShiftManaged.APowerRules'; GateClass = 'PowerShiftManaged.APowerGate'; AnyClass = '' }
if ($actor.managedName -cne 'PowerShiftManaged.AShiftPickerProbe' -or $pickers.Count -ne $expected.Count) {
    throw "Incorrect class selectors in $snapshot."
}
foreach ($name in $expected.Keys) {
    $selection = @($pickers | Where-Object name -CEQ $name)
    if ($selection.Count -ne 1 -or $selection[0].baseType -cne $expected[$name]) {
        throw "Incorrect $name selector base type in $snapshot."
    }
}
$before = (Get-FileHash -LiteralPath $saved).Hash
Invoke-PowerShiftProbe PickerReopen
if (!$ReopenOnly -and (Get-PickerGuids Picker) -cne (Get-PickerGuids PickerReopen)) {
    throw 'Reopening changed class selector variable GUIDs.'
}
if (Compare-Object $before (Get-FileHash -LiteralPath $saved).Hash) { throw 'Reopening modified the saved probe.' }
Write-Host "Verified ShiftPicker class selections and cold reopen. Reports: $reports"
