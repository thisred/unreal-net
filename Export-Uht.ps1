#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Engine = 'C:\Program Files\Epic Games\UE_5.7',
    [string] $Project,
    [switch] $Standalone
)

$ErrorActionPreference = 'Stop'
if (Test-Path -LiteralPath "$Engine\Engine\Binaries") {
    $Engine = Join-Path $Engine 'Engine'
}
$Engine = (Resolve-Path -LiteralPath $Engine).Path
$sdk = "$Engine\Binaries\ThirdParty\DotNet\8.0.412\win-x64\dotnet.exe"
$ubt = "$Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.dll"
if (!$Project) {
    if ($Standalone) { throw 'Specify -Project <path to .uproject> for standalone export.' }
    $Project = "$PSScriptRoot\Orbit.uproject"
}
$Project = (Resolve-Path -LiteralPath $Project).Path
if ([IO.Path]::GetExtension($Project) -ne '.uproject' -or !(Test-Path -LiteralPath $Project -PathType Leaf)) {
    throw "Expected a .uproject file, got $Project."
}
$root = Split-Path -Parent $Project
$target = [IO.Path]::GetFileNameWithoutExtension($Project)
$output = "$root\Intermediate\Bindings"
$exporter = "$PSScriptRoot\Tools\UhtExport"
$manifest = "$root\Intermediate\Build\Win64\$target\Shipping\$target.uhtmanifest"
New-Item -ItemType Directory -Force -Path $output | Out-Null

$environment = @{
    ORBIT_UHT_RUN = [Guid]::NewGuid().ToString('N')
    ORBIT_UHT_STANDALONE = [string][int]$Standalone.IsPresent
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
        --artifacts-path "$output\UhtExport"
    if ($LASTEXITCODE) { throw 'Failed to compile the UE 5.7 UHT exporter.' }

    $options = @('-Mode=UnrealHeaderTool', '-NoDefaultExporters', '-NoCodeGen', '-NoOutput', '-NoLog', "-Project=$Project")
    & $sdk $ubt @options "-Target=$target Win64 Shipping -Project=`"$Project`""
    if ($LASTEXITCODE) { throw "Failed to collect the $target target headers." }

    # Scope the exporter to this invocation. A normal UE build keeps its original manifest.
    $copy = Get-Content -Raw -LiteralPath $manifest | ConvertFrom-Json
    $copy.UhtPlugins = @("$output\UhtExport\bin\UhtExport\release\UhtExport.dll")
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
