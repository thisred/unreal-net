#requires -Version 7.2
[CmdletBinding()]
param([string] $Engine = (& "$PSScriptRoot/Tools/CLI/DefaultEngine.ps1"))
$ErrorActionPreference = 'Stop'
& dotnet run --project "$PSScriptRoot\Tools\ScriptExport\Orbit.ScriptExport.csproj" -c Release -- $PSScriptRoot
if ($LASTEXITCODE) { throw 'C# script export failed.' }
& "$PSScriptRoot\Export-Uht.ps1" -Engine $Engine
& dotnet run --project "$PSScriptRoot\Tools\Generator\Orbit.Generator.csproj" -c Release -- $PSScriptRoot
if ($LASTEXITCODE) { throw 'Binding generation failed.' }
