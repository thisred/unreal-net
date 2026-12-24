#requires -Version 7.2
[CmdletBinding()]
param([string]$Engine = (Join-Path $HOME 'Epic Games/UE_5.9'))
$ErrorActionPreference = 'Stop'
$uat = Join-Path $Engine 'Engine/Build/BatchFiles/RunUAT.bat'
$project = Join-Path $PSScriptRoot 'PowerShiftNative.uproject'
$archive = Join-Path $PSScriptRoot 'out/Package'
& $uat BuildCookRun "-project=$project" -nop4 -unattended -utf8output -platform=Win64 -clientconfig=Shipping `
    -build -cook -SkipCookingEditorContent -stage -pak -iostore -package -archive "-archivedirectory=$archive" -nodebuginfo
if ($LASTEXITCODE -or !(Test-Path -LiteralPath "$archive/Windows/PowerShiftNative.exe")) {
    throw 'PowerShiftNative Shipping packaging failed.'
}
Write-Host "Ready: $archive/Windows/PowerShiftNative.exe"
