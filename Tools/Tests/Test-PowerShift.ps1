#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [switch] $ReopenOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" PowerShift DefaultsProbe PowerShiftDefaults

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
    Invoke-PowerShiftProbe Actor
}

$actor = (Get-Content -LiteralPath $snapshot -Raw | ConvertFrom-Json).actors[0]
$published = $actor.actorDefaults
if ($actor.managedName -cne 'PowerShiftManaged.ADefaultsProbe' -or
    $published.rootName -cne 'FacilityRoot' -or $published.tickGroup -cne 'PostPhysics' -or
    ($published.tags -join ',') -cne 'Lab.Changed,Probe.Static') {
    throw "Incorrect defaults saved in $snapshot."
}
$before = (Get-FileHash -LiteralPath $saved).Hash
Invoke-PowerShiftProbe ActorReopen
if (Compare-Object $before (Get-FileHash -LiteralPath $saved).Hash) { throw 'Reopening modified the saved probe.' }
Write-Host "Verified PowerShift actor defaults and cold reopen. Reports: $reports"
