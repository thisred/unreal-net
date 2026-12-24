#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [switch] $ReopenOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftPlayer ShiftPlayerProbe ShiftPlayerDefaults

if (!$ReopenOnly) {
    foreach ($path in $saved) {
        if (Test-Path -LiteralPath $path) { throw "Refusing to overwrite the existing probe: $path" }
    }
    # Reuse the actual player declarations without registering another default pawn.
    $player = [IO.File]::ReadAllText("$game/Managed/AShiftPlayer.cs")
    $start = $player.IndexOf('[CharacterDefaults(', [StringComparison]::Ordinal)
    $end = $player.IndexOf('internal void ResetView(', [StringComparison]::Ordinal)
    if ($start -lt 0 -or $end -le $start) { throw 'Cannot locate the sample character and camera declarations.' }
    $declaration = $player.Substring($start, $end - $start).TrimEnd()
    $name = 'public sealed partial class AShiftPlayer : ACharacter'
    if (!$declaration.Contains($name)) { throw 'Unexpected player declaration.' }
    $declaration = $declaration.Replace($name, 'public sealed partial class AShiftPlayerProbe : ACharacter')
    $source = @"
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass]
$declaration
}
"@
    [IO.File]::WriteAllText($file, $source)
    Invoke-PowerShiftProbe Character
}

$actor = (Get-Content -LiteralPath $snapshot -Raw | ConvertFrom-Json).actors[0]
$character = $actor.characterDefaults
$camera = $actor.defaultComponents[0].cameraDefaults
if ($actor.managedName -cne 'PowerShiftManaged.AShiftPlayerProbe' -or
    $character.capsuleRadius -ne 44 -or $character.capsuleHalfHeight -ne 96 -or
    $character.baseEyeHeight -ne 74 -or $character.useControllerRotationYaw -ne $false -or
    $character.maxWalkSpeed -ne 520 -or $character.canJump -ne $true -or
    $camera.z -ne 74 -or $camera.fieldOfView -ne 105 -or $camera.bloomIntensity -ne .5 -or
    $camera.manualExposure -ne $false -or $camera.exposureBias -ne 0 -or $camera.motionBlurAmount -ne 0) {
    throw "Incorrect character or camera defaults in $snapshot."
}
$before = (Get-FileHash -LiteralPath $saved).Hash
Invoke-PowerShiftProbe CharacterReopen
if (Compare-Object $before (Get-FileHash -LiteralPath $saved).Hash) { throw 'Reopening modified the saved probe.' }
Write-Host "Verified ShiftPlayer character and camera defaults and cold reopen. Reports: $reports"
