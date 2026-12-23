#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Destination = "$PSScriptRoot\out\Package\Windows\Orbit\Binaries\Win64\Managed",
    [string] $Artifacts = "$PSScriptRoot\out\PatchBuild"
)
$ErrorActionPreference = 'Stop'
$Artifacts = [IO.Path]::GetFullPath($Artifacts)
$target = Join-Path ([IO.Path]::GetFullPath($Destination)) 'Patch'
& dotnet build "$PSScriptRoot\Managed\Game\Orbit.Game.csproj" -c Release -p:PatchVersion=2 --artifacts-path $Artifacts
if ($LASTEXITCODE) { throw 'Failed to build V2' }
New-Item -ItemType Directory -Path $target -Force | Out-Null
$file = Join-Path $target 'Orbit.Game.dll'
$staging = "$file.$([guid]::NewGuid().ToString('N')).tmp"
Copy-Item -LiteralPath "$Artifacts\bin\Orbit.Game\release\Orbit.Game.dll" -Destination $staging
[IO.File]::Move($staging, $file, $true)
Write-Host "Installed V2 at $file"
