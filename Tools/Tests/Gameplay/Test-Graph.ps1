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
[IO.File]::WriteAllText("$root/Config/DefaultEngine.ini", 'GameDefaultMap=/Engine/Maps/Entry')
$name = 'Lobby'
$gameBuild = "$work/Game"
$common = [IO.Directory]::CreateDirectory("${gameBuild}1/bin/$name/release")
[IO.File]::WriteAllText("$common/Common.dll", 'shared')
foreach ($feature in $features) {
    $folder = [IO.Directory]::CreateDirectory("$featureBuild/$($feature.Id)/bin/$($feature.Project.BaseName)/release")
    foreach ($assembly in $feature.Assemblies) { [IO.File]::WriteAllText("$folder/$assembly.dll", $assembly) }
}
foreach ($serverBuild in $false,$true) {
    $managed = [IO.Directory]::CreateDirectory("$root/Managed-$serverBuild").FullName
    Publish-UnrealNetFeatures -Server:$serverBuild
    $catalog = Get-Content "$managed/Orbit.Features.json" -Raw | ConvertFrom-Json
    $distribution = if ($serverBuild) { $managed } else { "$root/out" }
    $file = "$distribution/Features/$($catalog.BuildId)/B/Rules.dll"
    if ($catalog.Features[1].Sizes.'Rules.dll' -ne 5 -or
        $catalog.Features[1].Files.'Rules.dll' -cne (Get-FileHash -LiteralPath $file).Hash) {
        throw 'Invalid published gameplay sizes, digest or delivery path.'
    }
}
$generatedRule = '+DirectoriesToAlwaysCook=(Path="/Game/UnrealNet/Generated")'
Invoke-UnrealNetCookWithChunks -ProjectRoot $root -Features @() -Cook {
    if ([IO.File]::ReadAllText($ini) -cne '; original') { throw 'Unexpected settings for a native-only game.' }
}
Invoke-UnrealNetCookWithChunks -ProjectRoot $root -Features @() -CookGeneratedClasses -Cook {
    $text = [IO.File]::ReadAllText($ini)
    if (!$text.Contains($generatedRule) -or $text.Contains('+MapsToCook=')) { throw 'Missing standalone factory rule.' }
}
if ([IO.File]::ReadAllText($ini) -cne '; original') { throw 'Factory settings leaked.' }
try {
    Invoke-UnrealNetCookWithChunks -ProjectRoot $root -Features $features -LobbyMap '/Engine/Maps/Entry' -CookGeneratedClasses -Cook {
        $text = [IO.File]::ReadAllText($ini)
        if (!$text.Contains('/Game/B/Play') -or !$text.Contains('/Game/A/Play')) { throw 'Missing map rule.' }
        if (!$text.Contains($generatedRule)) { throw 'Missing factory rule with features.' }
        [IO.File]::AppendAllText($ini,"`n; edited during cook")
        throw 'fixture cook failed'
    }
} catch { if ($_.Exception.Message -ne 'fixture cook failed') { throw } }
if ([IO.File]::ReadAllText($ini) -cne "; original`n; edited during cook") { throw 'Failed to restore cook settings.' }

$conflict = [pscustomobject]@{ Map = '/Game/unrealnet/Feature/Play'; Chunk = 3 }
try {
    Invoke-UnrealNetCookWithChunks -ProjectRoot $root -Features @($conflict) -CookGeneratedClasses -Cook {
        throw 'An optional chunk captured generated classes.'
    }
} catch { if ($_.Exception.Message -notlike 'Generated C# classes must stay in the base game.*') { throw } }

Write-TestProject $b '/Game/B/Play' @($a)
Assert-Rejected 'Cross-feature'
Write-TestProject $b '/Game/B/Play' @($rules)
Write-TestProject $rules '' @($b)
Assert-Rejected 'Circular'
Write-TestProject $b '/Game/A/Play' @()
Assert-Rejected 'unique OrbitMap'
Write-TestProject $gameProject '' @()
Assert-Rejected 'Shared library'
Write-Host 'PASS: libraries, delivery sizes, client/server roots, imports, cycles, maps, generated classes and failed cook cleanup.'
