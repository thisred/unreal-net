#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftMethods PowerLab Calibration -Prepared
$source = "$game/Managed/APowerLab.cs"
$fixture = "$game/Managed/ShiftProbeMethods.cs"
$helper = "$game/Managed/ShiftProbeBonus.cs"
$managed = "$game/Binaries/UnrealNet/Win64/Managed"
foreach ($item in $fixture, $helper, "$managed/Patch/Orbit.Game.dll") {
    if (Test-Path -LiteralPath $item) { throw "Expected a clean PIE fixture. Found $item." }
}
$original = [IO.File]::ReadAllBytes($source)
$code = [IO.File]::ReadAllText($source)
$old = 'public void RestartChamber() => State.RequestReset = true;'
$new = 'public void RestartChamber() => ShiftProbe();'
if (!$code.Contains($old)) { throw 'Expected the original APowerLab.RestartChamber implementation.' }
$protected = @($source, "$game/Content/PowerShift/Calibration.umap", "$managed/EditorTypes.json", "$managed/NativeTypes.json")
$before = (Get-FileHash -LiteralPath $protected).Hash
try {
    Invoke-PowerShiftProbe Methods
} finally {
    # Limit interrupted-run recovery to the exact replacement and our two private fixtures.
    if ([IO.File]::ReadAllText($source) -ceq $code.Replace($old, $new)) {
        [IO.File]::WriteAllBytes($source, $original)
    }
    foreach ($item in $fixture, $helper) {
        if ([IO.File]::Exists($item) -and [IO.File]::ReadAllText($item).StartsWith('// UnrealNet ShiftMethods PIE fixture')) {
            Remove-Item -LiteralPath $item
        }
    }
}
if (Compare-Object $before (Get-FileHash -LiteralPath $protected).Hash) { throw 'A protected PowerShift input changed.' }
if (Test-Path -LiteralPath "$managed/Patch/Orbit.Game.dll") { throw 'PIE unexpectedly installed a replacement DLL.' }
Write-Host "Verified PowerShift incremental methods, helper classes, signature changes and rejected edits. Reports: $reports"
