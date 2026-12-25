#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(Mandatory)] [switch] $Prepared
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftAI ShiftSentinel ShiftAI -Prepared
$inputs = @($file, "$game/Content/PowerShift/Calibration.umap")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe 'NavMesh'
Invoke-PowerShiftProbe 'Native'
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'The AI probe changed the sample.' }
Write-Host "Verified the PowerShift AI controller, behavior tree, blackboard and round trip. Reports are in $reports."
