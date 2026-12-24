#requires -Version 7.2
# Assemble a clean multi-entry project without changing the single-DLL PowerShift sample.
param([Parameter(Mandatory)][string] $Destination)
$ErrorActionPreference = 'Stop'
$source = (Get-Item -LiteralPath "$PSScriptRoot/../../../Samples/PowerShiftManaged").FullName
$game = [IO.Path]::GetFullPath($Destination)
if (Test-Path -LiteralPath $game) { throw "Expected a new directory: $game" }
$lobby = "$game/Managed"
$feature = "$game/Features/PowerShift"
$rules = "$feature/Rules"
$entry = "$feature/Managed"
$practice = "$game/Features/Practice/Managed"
$shared = "$game/Shared/Journey"
foreach ($dir in $lobby,$rules,$entry,$practice,$shared) { [IO.Directory]::CreateDirectory($dir) | Out-Null }
foreach ($item in 'PowerShiftManaged.uproject','Config','Content','Source') {
    Copy-Item -LiteralPath "$source/$item" -Destination $game -Recurse
}
$ini = "$game/Config/DefaultEngine.ini"
$engine = [IO.File]::ReadAllText($ini).Replace('/Script/OrbitBridge.OrbitPlayerGameMode','/Script/Engine.GameModeBase')
[IO.File]::WriteAllText($ini, $engine.Replace('/Game/PowerShift/Calibration','/Engine/Maps/Entry'))
$project = 'PowerShiftManaged.csproj'
$lobbyProject = [IO.File]::ReadAllText("$source/Managed/$project")
[IO.File]::WriteAllText("$lobby/$project", $lobbyProject.Replace('</ItemGroup>', '<ProjectReference Include="../Shared/Journey/Game.Shared.csproj" /></ItemGroup>'))
[IO.File]::WriteAllText("$shared/Game.Shared.csproj", '<Project Sdk="Microsoft.NET.Sdk"><PropertyGroup><TargetFramework>net11.0</TargetFramework></PropertyGroup></Project>')
Copy-Item -LiteralPath "$PSScriptRoot/Journey.cs" -Destination $shared
Copy-Item -LiteralPath "$PSScriptRoot/Lobby.cs" -Destination $lobby
Copy-Item -LiteralPath "$PSScriptRoot/Practice.cs" -Destination $practice
# All generated actor types live in the private library. The entry also exercises cross-world state.
Copy-Item -LiteralPath "$PSScriptRoot/PowerShift.cs" -Destination $entry
foreach ($file in Get-ChildItem -LiteralPath "$source/Managed" -File -Filter '*.cs') {
    if ($file.Name -ne 'GameEntry.cs') { Copy-Item -LiteralPath $file.FullName -Destination $rules }
}
$template = [IO.File]::ReadAllText("$source/Managed/$project").Replace('../Intermediate','../../../Intermediate')
[IO.File]::WriteAllText("$rules/PowerShift.Rules.csproj",$template.Replace('Orbit.Game','PowerShift.Rules'))
[IO.File]::WriteAllText("$entry/Game.PowerShift.csproj",$template.Replace('Orbit.Game','Game.PowerShift').Replace('</Project>',@'
  <PropertyGroup>
    <OrbitMap>/Game/PowerShift/Calibration</OrbitMap>
    <OrbitGameMode>/Script/OrbitBridge.OrbitPlayerGameMode</OrbitGameMode>
    <OrbitChunk>1</OrbitChunk>
  </PropertyGroup>
  <ItemGroup>
    <ProjectReference Include="../Rules/PowerShift.Rules.csproj" />
    <ProjectReference Include="../../../Shared/Journey/Game.Shared.csproj" />
  </ItemGroup>
</Project>
'@))
[IO.File]::WriteAllText("$practice/Game.Practice.csproj",$template.Replace('Orbit.Game','Game.Practice').Replace('</Project>',@'
  <PropertyGroup>
    <OrbitMap>/Engine/Maps/Templates/Template_Default</OrbitMap>
  </PropertyGroup>
  <ItemGroup>
    <ProjectReference Include="../../../Shared/Journey/Game.Shared.csproj" />
  </ItemGroup>
</Project>
'@))
