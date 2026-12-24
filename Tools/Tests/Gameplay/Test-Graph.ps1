#requires -Version 7.2
# Exercises discovery and rejection without requiring UHT, a cook or a running game.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = [IO.Directory]::CreateDirectory("$PSScriptRoot/../../../out/FeatureGraph-$([guid]::NewGuid().ToString('N'))").FullName
$work = "$root/Intermediate/UnrealNet"
$editorMode = $false
$gameProject = "$root/Managed/Lobby.csproj"
. "$PSScriptRoot/../../CLI/Features.ps1"
. "$PSScriptRoot/../../CLI/Chunks.ps1"

function Write-TestProject([string] $File, [string] $Map, [string[]] $References) {
    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($File)) | Out-Null
    $items = foreach ($item in $References) { '<ProjectReference Include="' + $item + '"/>' }
    [IO.File]::WriteAllText($File,(@"
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup><TargetFramework>net11.0</TargetFramework><OrbitMap>$Map</OrbitMap></PropertyGroup>
  <ItemGroup>$items</ItemGroup>
</Project>
"@))
}

function Assert-Rejected([string] $Pattern) {
    try { $null = Get-UnrealNetFeatureGraph }
    catch {
        if ($_.Exception.Message -notmatch $Pattern) { throw }
        return
    }
    throw "Expected diagnostic '$Pattern'."
}

$shared = "$root/Shared/Common.csproj"
$a = "$root/Features/A/Managed/A.csproj"
$b = "$root/Features/B/Managed/B.csproj"
$rules = "$root/Features/B/Rules/Rules.csproj"
Write-TestProject $gameProject '' @($shared)
Write-TestProject $shared '' @()
Write-TestProject $a '/Game/A/Play' @($shared)
Write-TestProject $b '/Game/B/Play' @($rules,$shared)
Write-TestProject $rules '' @()
$features = @(Get-UnrealNetFeatureGraph)
if ($features.Count -ne 2 -or ($features[1].Assemblies -join ',') -cne 'B,Rules' -or
    ($features[0].Shared -join ',') -cne 'Common') { throw 'Shared/private ownership changed.' }

$ini = "$root/Config/DefaultGame.ini"
[IO.Directory]::CreateDirectory("$root/Config") | Out-Null
[IO.File]::WriteAllText($ini,'; original')
try {
    Invoke-UnrealNetCookWithChunks -ProjectRoot $root -Features $features -LobbyMap '/Engine/Maps/Entry' -Cook {
        $text = [IO.File]::ReadAllText($ini)
        if (!$text.Contains('/Game/B/Play') -or !$text.Contains('/Game/A/Play')) { throw 'Missing map rule.' }
        throw 'fixture cook failed'
    }
} catch { if ($_.Exception.Message -ne 'fixture cook failed') { throw } }
if ([IO.File]::ReadAllText($ini) -cne '; original') { throw 'Cook settings leaked.' }

Write-TestProject $b '/Game/B/Play' @($a)
Assert-Rejected 'Cross-feature'
Write-TestProject $b '/Game/B/Play' @($rules)
Write-TestProject $rules '' @($b)
Assert-Rejected 'Circular'
Write-TestProject $b '/Game/A/Play' @()
Assert-Rejected 'unique OrbitMap'
Write-TestProject $gameProject '' @()
Assert-Rejected 'Shared library'
Write-Host 'PASS: public and private libraries, cross-feature imports, cycles, duplicate maps and failed cook cleanup.'
