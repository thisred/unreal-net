#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Engine = 'C:\Program Files\Epic Games\UE_5.7',
    [switch] $InitOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$cli = Join-Path $root 'unreal-net.ps1'
$game = Join-Path $root "out/Queries-$([guid]::NewGuid().ToString('N').Substring(0,8))/QueryLab"
& $cli init $game -Engine $Engine

# Verify each fixture before the template publishes its normal success row.
# Exceptions use the existing Beacon.csv error path, and verify checks both DLL reloads.
$beacon = "$game/Managed/AQueryLabBeacon.cs"
$source = [IO.File]::ReadAllText($beacon)
$hook = 'await World.NextFrameAsync();'
if ($source.Split($hook, [StringSplitOptions]::None).Length -ne 2) { throw "Expected one frame wait in $beacon." }
Copy-Item -LiteralPath "$PSScriptRoot/WorldQueries.cs" -Destination "$game/Managed"
[IO.File]::WriteAllText($beacon, $source.Replace($hook, "$hook`n            await WorldQueries.VerifyAsync(this);"))
if ($InitOnly) { return $game }

& $cli build $game -Engine $Engine
& $cli verify $game -Engine $Engine
Write-Host "PASS V1 -> V2 -> V1 world queries, input and physics handle. Report at $game/out/Verify.json"
