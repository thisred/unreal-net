#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(Mandatory)] [switch] $Prepared,
    [switch] $Render
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftAssets ShiftSentinel ShiftAssets -Prepared
$inputs = @($file, "$game/Content/PowerShift/Calibration.umap")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe 'Native' -Capture:$Render
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'The Assets probe changed the sample.' }
Write-Host "Verified the PowerShift challenge record, primary asset ID and Niagara component. Reports are in $reports."
