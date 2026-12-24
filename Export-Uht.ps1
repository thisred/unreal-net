#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Engine = (& "$PSScriptRoot/Tools/CLI/DefaultEngine.ps1"),
    [string] $Project,
    [switch] $Standalone
)

$ErrorActionPreference = 'Stop'
if (Test-Path -LiteralPath "$Engine\Engine\Binaries") {
    $Engine = Join-Path $Engine 'Engine'
}
$Engine = (Resolve-Path -LiteralPath $Engine).Path
$ubt = "$Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.dll"
# The exporter runs in UBT's process. Select the matching bundled SDK even when
# the game assemblies target a newer .NET runtime (UE 5.7 uses 8, 5.9 uses 10).
$runtime = Get-Content -LiteralPath ([IO.Path]::ChangeExtension($ubt, 'runtimeconfig.json')) -Raw | ConvertFrom-Json
$tfm = $runtime.runtimeOptions.tfm
if ($tfm -notmatch '^net(\d+\.\d+)$') { throw "Unsupported UnrealBuildTool framework: $tfm" }
$versionPattern = '^' + [regex]::Escape($Matches[1]) + '(?:\.\d+)?$'
$sdk = Get-ChildItem -LiteralPath "$Engine\Binaries\ThirdParty\DotNet" -Directory |
    Where-Object { $_.Name -match $versionPattern -and [IO.File]::Exists("$($_.FullName)\win-x64\dotnet.exe") } |
    Sort-Object { [version]$_.Name } -Descending |
    Select-Object -First 1 | ForEach-Object { "$($_.FullName)\win-x64\dotnet.exe" }
if (!$sdk) { throw "Missing bundled Win64 SDK for $tfm at $Engine." }
if (!$Project) {
    if ($Standalone) { throw 'Specify -Project <path to .uproject> for standalone export.' }
    $Project = "$PSScriptRoot\Orbit.uproject"
}
$Project = (Resolve-Path -LiteralPath $Project).Path
if ([IO.Path]::GetExtension($Project) -ne '.uproject' -or !(Test-Path -LiteralPath $Project -PathType Leaf)) {
    throw "Expected a .uproject file, got $Project."
}
$root = Split-Path -Parent $Project
# Resolve the same API file as Orbit.Generator before starting UBT in the project's directory.
$apiRoot = if ($Standalone) { $PSScriptRoot } else { $root }
$api = "$apiRoot\Tools\Generator\Api.json"
if ($Standalone -and [IO.File]::Exists("$root\Managed\Api.json")) { $api = "$root\Managed\Api.json" }
if (![IO.File]::Exists($api)) { throw "Missing API specification: $api" }
$target = [IO.Path]::GetFileNameWithoutExtension($Project)
$output = "$root\Intermediate\Bindings"
$exporter = "$PSScriptRoot\Tools\UhtExport"
$exportBuild = & "$PSScriptRoot/Tools/CLI/BuildCache.ps1" "$output\UhtExport"
$manifestDir = "$root\Intermediate\Build\Win64\$target"
$engineVersion = Get-Content -LiteralPath "$Engine\Build\Build.version" -Raw | ConvertFrom-Json
$sharedManifest = [version]"$($engineVersion.MajorVersion).$($engineVersion.MinorVersion)" -ge [version]'5.9'
if (!$sharedManifest) { $manifestDir = "$manifestDir\Shipping" }
$manifest = "$manifestDir\$target.uhtmanifest"
New-Item -ItemType Directory -Force -Path $output | Out-Null

$environment = @{
    ORBIT_UHT_RUN = [Guid]::NewGuid().ToString('N')
    ORBIT_UHT_STANDALONE = [string][int]$Standalone.IsPresent
    ORBIT_UHT_API = $api
    DOTNET_CLI_HOME = $output
    DOTNET_CLI_TELEMETRY_OPTOUT = '1'
    DOTNET_NOLOGO = '1'
    DOTNET_GENERATE_ASPNET_CERTIFICATE = 'false'
    TEMP = $output
    TMP = $output
}
$original = @{}
Push-Location -LiteralPath $root
try {
    foreach ($key in $environment.Keys) {
        $original[$key] = [Environment]::GetEnvironmentVariable($key)
        [Environment]::SetEnvironmentVariable($key, $environment[$key])
    }
    & $sdk build "$exporter\UhtExport.csproj" -c Release "-p:EngineDir=$Engine" -p:UseSharedCompilation=false `
        "-p:UhtTargetFramework=$tfm" --artifacts-path $exportBuild
    if ($LASTEXITCODE) { throw "Failed to compile the UHT exporter for $tfm." }

    $options = @('-Mode=UnrealHeaderTool', '-WaitMutex', '-NoDefaultExporters', '-NoCodeGen', '-NoOutput', '-NoLog', "-Project=$Project")
    # Avoid an intermittent first-pass null reference in 5.9's parallel ControlRig header parse.
    if ($sharedManifest) { $options += '-NoGoWide' }
    & $sdk $ubt @options "-Target=$target Win64 Shipping -Project=`"$Project`""
    if ($LASTEXITCODE) { throw "Failed to collect the $target target headers." }

    # Scope the exporter to this invocation. A normal UE build keeps its original manifest.
    $copy = Get-Content -Raw -LiteralPath $manifest | ConvertFrom-Json
    $copy.UhtPlugins = @("$exportBuild\bin\UhtExport\release\UhtExport.dll")
    $copy.ExternalDependenciesFile = "$output\$target.deps"
    $copy | ConvertTo-Json -Depth 32 -Compress | Set-Content -LiteralPath "$output\$target.uhtmanifest" -Encoding utf8NoBOM
    & $sdk $ubt @options $Project "$output\$target.uhtmanifest" -OrbitSurface
    if ($LASTEXITCODE) { throw "UHT failed to export the $target bindings." }
    # UHT may skip an exporter with a missing module and still return success.
    $staging = "$output\surface.$($environment.ORBIT_UHT_RUN).json"
    if (!(Test-Path -LiteralPath $staging -PathType Leaf)) { throw 'UHT skipped the OrbitSurface exporter.' }
    $surface = Get-Content -Raw -LiteralPath $staging | ConvertFrom-Json
    Move-Item -LiteralPath $staging -Destination "$output\surface.json" -Force
    Write-Host "UHT exported $($surface.methods.Count) methods, $($surface.events.Count) events, $($surface.widgets.Count) widgets."
}
finally {
    foreach ($key in $original.Keys) {
        [Environment]::SetEnvironmentVariable($key, $original[$key])
    }
    Pop-Location
}
