#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(Mandatory)] [switch] $Prepared
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftAbility ShiftSentinel ShiftAbility -Prepared
$inputs = @($file, "$game/Content/PowerShift/Calibration.umap")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe 'Native'
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'The Ability probe changed the sample.' }
Write-Host "Verified the PowerShift server ability, tag container, timed effect, recast guard and expiration. Reports are in $reports."
