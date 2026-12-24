#requires -Version 7.2
[CmdletBinding()]
param([string] $Bindings)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

# Exercise the actual CLI, C# compiler and script exporter without launching UE. Only
# the native module is a stand-in for the file hashed by prepare.
$sdk = (Resolve-Path "$PSScriptRoot/../..").Path
$cli = "$sdk/unreal-net.ps1"
$game = "$sdk/out/Candidate-$([guid]::NewGuid().ToString('N').Substring(0,8))/CandidateLab"
& $cli init $game
$work = "$game/Intermediate/UnrealNet"
$artifacts = & "$sdk/Tools/CLI/BuildCache.ps1" "$work/Build"
$managed = "$game/Binaries/UnrealNet/Win64/Managed"
$player = "$game/Plugins/OrbitBridge/Binaries/Win64/UnrealEditor-OrbitBridge.dll"
$header = "$game/Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h"
foreach ($dir in "$work/References", "$managed/Patch", (Split-Path -Parent $player)) {
    [IO.Directory]::CreateDirectory($dir) | Out-Null
}
$options = @('-c', 'Release', '--nologo', '-v:q', '--artifacts-path', $artifacts)
if ($Bindings) { $options += "-p:OrbitBindingsFile=$((Resolve-Path -LiteralPath $Bindings).Path)" }
& dotnet build "$sdk/Tools/ScriptExport" -p:OrbitStandalone=true @options
if ($LASTEXITCODE) { throw 'Script exporter build failed.' }
& dotnet build "$sdk/Tools/BehaviorGenerator" @options
if ($LASTEXITCODE) { throw 'Source generator build failed.' }
$export = "$artifacts/bin/Orbit.ScriptExport/release"
Copy-Item -LiteralPath "$artifacts/bin/Orbit.BehaviorGenerator/release/Orbit.BehaviorGenerator.dll" -Destination "$work/References"
foreach ($dir in "$work/References", $managed) {
    Copy-Item -LiteralPath "$export/Orbit.Bindings.dll","$export/Orbit.Contracts.dll" -Destination $dir
}
& dotnet build "$game/Managed" -c Release --artifacts-path "$work/EditorGame1" --nologo -v:q
if ($LASTEXITCODE) { throw 'Game build failed.' }
Copy-Item -LiteralPath "$work/EditorGame1/bin/CandidateLab/release/Orbit.Game.dll" -Destination $managed
& dotnet "$export/Orbit.ScriptExport.dll" --assembly "$managed/Orbit.Game.dll" $game
if ($LASTEXITCODE) { throw 'Script export failed.' }
Copy-Item -LiteralPath "$work/EditorTypes.json" -Destination "$managed/NativeTypes.json"
Copy-Item -LiteralPath "$work/EditorTypes.json" -Destination "$managed/EditorTypes.json"
[IO.File]::WriteAllText($player, 'native module')
[IO.File]::WriteAllText("$managed/Patch/Orbit.Game.dll", 'previous patch')
@{
    Player = (Get-FileHash -LiteralPath $player).Hash
    Header = (Get-FileHash -LiteralPath $header).Hash
    Api = (Get-FileHash -LiteralPath "$sdk/Tools/Generator/Api.json").Hash
    AutomaticComponents = $true
    Bindings = (Get-FileHash -LiteralPath "$managed/Orbit.Bindings.dll").Hash
    Contracts = (Get-FileHash -LiteralPath "$managed/Orbit.Contracts.dll").Hash
} | ConvertTo-Json | Set-Content -LiteralPath "$work/Editor.json"

function Test-Candidate([string] $Mode, [string] $Expected, [string] $Id = [guid]::NewGuid().ToString('N')) {
    $live = @("$managed/Orbit.Game.dll","$managed/Patch/Orbit.Game.dll","$managed/NativeTypes.json","$managed/EditorTypes.json")
    $before = (Get-FileHash -LiteralPath $live).Hash
    $stage = "$managed/Stage/$Id"
    $log = & "$PSHOME/pwsh.exe" -NoProfile -NonInteractive -File $cli $Mode $game -Candidate $Id 2>&1
    $status = $LASTEXITCODE
    $hints = @($log | Where-Object { "$_".StartsWith('[UnrealNet:') })
    if (Compare-Object $before (Get-FileHash -LiteralPath $live).Hash -SyncWindow 0) { throw 'Candidate touched active files.' }
    if ($Expected -eq 'CompilerError') {
        if (!$status -or $hints.Count -or (Test-Path -LiteralPath $stage) -or !($log -match 'CS\d{4}')) {
            throw "Expected ordinary C# diagnostics. Received $log"
        }
        return
    }
    if ($Expected) {
        if (!$status -or $hints.Count -ne 1 -or $hints[0] -cne $Expected -or (Test-Path -LiteralPath $stage)) {
            throw "Expected $Expected. Received $log"
        }
        return
    }
    $version = if ($Mode -eq 'compile') { 1 } else { 2 }
    if ($status -or $hints.Count -or
        (Get-FileHash "$stage/Orbit.Game.dll").Hash -ne (Get-FileHash "$work/EditorGame$version/bin/CandidateLab/release/Orbit.Game.dll").Hash -or
        (Get-FileHash "$stage/EditorTypes.json").Hash -ne (Get-FileHash "$work/Check/Intermediate/UnrealNet/EditorTypes.json").Hash) {
        throw "Bad staged $Mode. $log"
    }
}

function Publish-TestLayout {
    $id = [guid]::NewGuid().ToString('N')
    Test-Candidate compile '' $id
    # Simulate editor publication. PIE must compare with the active dynamic layout.
    Copy-Item -LiteralPath "$managed/Stage/$id/EditorTypes.json" -Destination "$managed/EditorTypes.json" -Force
}

Test-Candidate patch
$source = "$game/Managed/ACandidateLabBeacon.cs"
$original = [IO.File]::ReadAllText($source)
[IO.File]::WriteAllText($source, "$original`n#error invalid source")
Test-Candidate patch CompilerError
[IO.File]::WriteAllText($source, $original.Replace('UProperty(0,', 'UProperty(20,'))
Test-Candidate patch '[UnrealNet:StopPIE] ACandidateLabBeacon.DistanceMoved'
Publish-TestLayout
Test-Candidate patch
# Metadata alone must stop PIE but can be staged without a native rebuild.
[IO.File]::WriteAllText($source, $original.Replace('UProperty(0,', 'UProperty(20, ClampMin = 0,'))
Test-Candidate patch '[UnrealNet:StopPIE] ACandidateLabBeacon.DistanceMoved'
Test-Candidate compile
$extra = '[ActorClassProperty] public ActorClass? ExtraValue { get; private set; }'
[IO.File]::WriteAllText($source, $original.Replace('public override void BeginPlay()', "$extra`n    public override void BeginPlay()"))
Test-Candidate patch '[UnrealNet:Prepare] ACandidateLabBeacon.ExtraValue'
Test-Candidate compile '[UnrealNet:Prepare] ACandidateLabBeacon.ExtraValue'

# A change inside an array of structs in a map leaves the owner's property
# declaration unchanged. Stage each edit, then simulate editor publication.
$bags = '[UProperty(BlueprintReadWrite = true)] public partial Dictionary<int, FBag> Bags { get; set; }'
$owner = $original.Replace('public override void BeginPlay()', "$bags`n    public override void BeginPlay()")
function Test-StructLayout([string[]] $Fields, [string] $Changed, [switch] $Reordered) {
    $members = foreach ($field in $Fields) { "[UProperty] public int $field { get; set; }" }
    [IO.File]::WriteAllText($source, @"
$owner
[UStruct] public struct FBag { [UProperty] public FItem[] Items { get; set; } }
[UStruct] public struct FItem { $members }
"@)
    if ($Reordered) { Test-Candidate patch; return }
    if ($Changed) { Test-Candidate patch "[UnrealNet:StopPIE] FItem.$Changed" }
    Publish-TestLayout
}
Test-StructLayout @('Count','Price')
Test-StructLayout @('Amount','Count','Price') Amount
Test-StructLayout @('Amount','Price') Count
# The exporter canonicalizes source order, so a pure reorder is safe during PIE.
Test-StructLayout @('Price','Amount') -Reordered

# The enum is reached only through a struct nested in containers. Entries sort
# by their explicit byte values, independent of the order of the source lines.
function Set-CandidateEnum([string] $Entries) {
    [IO.File]::WriteAllText($source, @"
$owner
[UStruct] public struct FBag { [UProperty] public FItem[] Items { get; set; } }
[UStruct] public struct FItem { [UProperty] public ECandidateTier Tier { get; set; } }
[UEnum] public enum ECandidateTier : byte { $Entries }
"@)
}
Set-CandidateEnum 'Rare = 7, Common = 0'
Publish-TestLayout
Set-CandidateEnum 'Legendary = 254, Common = 0, Rare = 7'
Test-Candidate patch '[UnrealNet:StopPIE] ECandidateTier.Legendary'
Publish-TestLayout
Set-CandidateEnum 'Common = 0, Rare = 7, Legendary = 254'
Test-Candidate patch
Set-CandidateEnum 'Common = 0, Rare = 8, Legendary = 254'
Test-Candidate patch '[UnrealNet:StopPIE] ECandidateTier.Rare'

[IO.File]::WriteAllText("$managed/Orbit.Features.json", '{}')
Test-Candidate patch '[UnrealNet:Feature] Orbit.Features.json'
Write-Host 'PASS staged compile and patch, nested struct and enum edits, active vs native schemas, feature guard and no writes to active outputs.'
