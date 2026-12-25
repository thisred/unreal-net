#requires -Version 7.2
[CmdletBinding()]
param([Parameter(Mandatory)] [string] $Project, [Parameter(Mandatory)] [string] $Engine)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$game = (Get-Item -LiteralPath $Project).FullName
$file = "$game/Managed/AShiftProxiesProbe.cs"
if ($game -notmatch '[/\\]out[/\\]' -or !(Test-Path -LiteralPath "$game/PowerShiftManaged.uproject") -or
    (Test-Path -LiteralPath $file)) { throw 'Use a temporary, prepared PowerShiftManaged project with no proxy fixture.' }

$bridge = "$game/Plugins/OrbitBridge"
$dll = "$bridge/Binaries/Win64/UnrealEditor-OrbitBridge.dll"
$native = @($dll, "$bridge/Binaries/Win64/UnrealEditor-UnrealNetEditor.dll", "$bridge/Source/OrbitBridge/Public/OrbitScriptTypes.h")
$managed = "$game/Binaries/UnrealNet/Win64/Managed"
$active = @("$managed/Orbit.Game.dll", "$managed/EditorTypes.json", "$managed/EditorIndex.json")
function Test-CompileRoute([string] $Path, [switch] $Reject) {
    $lines = & pwsh -NoProfile -File "$PSScriptRoot/../../unreal-net.ps1" compile $game -Engine $Engine 2>&1
    $log = $lines -join [Environment]::NewLine
    if (($LASTEXITCODE -ne 0) -ne $Reject.IsPresent -or !$log.Contains($Path) -or
        ($Path -ne '[UnrealNet:Native]' -and $log.Contains('[UnrealNet:Native]'))) { throw "Expected $Path. $log" }
    Write-Host "PASS $Path"
}

$initial = (Get-FileHash -LiteralPath $native).Hash
& "$PSScriptRoot/Test-ShiftProxies.ps1" -Project $game -SeedOnly
$source = [IO.File]::ReadAllText($file)
$edited = $source.Replace('units * 2;', 'units * 4;')
$broken = $edited + "`n#error ExpectedInvalidCandidate"
try {
    Test-CompileRoute '[UnrealNet:Layout]'
    if (![IO.File]::ReadAllText($active[1]).Contains('AShiftSecondMeter')) { throw 'Layout did not activate.' }
    $original = (Get-FileHash -LiteralPath $active[0]).Hash
    [IO.File]::WriteAllText($file, $edited)
    Test-CompileRoute '[UnrealNet:Managed]'
    if ((Get-FileHash -LiteralPath $active[0]).Hash -eq $original) { throw 'The method update was not installed.' }
    $lastGood = (Get-FileHash -LiteralPath $active).Hash
    [IO.File]::WriteAllText($file, $broken)
    Test-CompileRoute 'ExpectedInvalidCandidate' -Reject
    $locked = [IO.File]::Open($dll, 'Open', 'Read', 'Read')
    try { Test-CompileRoute 'is in use' -Reject } finally { $locked.Dispose() }
    if ((Compare-Object $lastGood (Get-FileHash -LiteralPath $active).Hash) -or
        (Compare-Object $initial (Get-FileHash -LiteralPath $native).Hash)) { throw 'Unexpected active or native changes.' }
} finally {
    if ([IO.File]::ReadAllText($file) -cnotin $source,$edited,$broken) { throw "Preserving modified $file" }
    [IO.File]::WriteAllText($file, $source)
}
& "$PSScriptRoot/Test-ShiftProxies.ps1" -Project $game -Engine $Engine
& "$PSScriptRoot/Test-ShiftProxies.ps1" -Project $game -Clean
Test-CompileRoute '[UnrealNet:Native]'
Write-Host 'PASS automatic native rebuild after removing reflected declarations.'
