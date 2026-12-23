#requires -Version 7.2
[CmdletBinding()]
param([string] $Engine = 'C:\Program Files\Epic Games\UE_5.7')

$ErrorActionPreference = 'Stop'
if (Test-Path -LiteralPath "$Engine\Engine\Binaries") {
    $Engine = Join-Path $Engine 'Engine'
}
$Engine = (Resolve-Path -LiteralPath $Engine).Path
$sdk = "$Engine\Binaries\ThirdParty\DotNet\8.0.412\win-x64\dotnet.exe"
$ubt = "$Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.dll"
$project = "$PSScriptRoot\Orbit.uproject"
$output = "$PSScriptRoot\Intermediate\Bindings"
$exporter = "$PSScriptRoot\Tools\UhtExport"
$manifest = "$PSScriptRoot\Intermediate\Build\Win64\Orbit\Shipping\Orbit.uhtmanifest"
New-Item -ItemType Directory -Force -Path $output | Out-Null

$environment = @{
    ORBIT_UHT_RUN = [Guid]::NewGuid().ToString('N')
    DOTNET_CLI_HOME = $output
    DOTNET_CLI_TELEMETRY_OPTOUT = '1'
    DOTNET_NOLOGO = '1'
    DOTNET_GENERATE_ASPNET_CERTIFICATE = 'false'
    TEMP = $output
    TMP = $output
}
$original = @{}
Push-Location -LiteralPath $PSScriptRoot
try {
    foreach ($key in $environment.Keys) {
        $original[$key] = [Environment]::GetEnvironmentVariable($key)
        [Environment]::SetEnvironmentVariable($key, $environment[$key])
    }
    & $sdk build "$exporter\UhtExport.csproj" -c Release "-p:EngineDir=$Engine" -p:UseSharedCompilation=false
    if ($LASTEXITCODE) { throw 'Failed to compile the UE 5.7 UHT exporter.' }

    $options = @('-Mode=UnrealHeaderTool', '-NoDefaultExporters', '-NoCodeGen', '-NoOutput', '-NoLog', "-Project=$project")
    & $sdk $ubt @options "-Target=Orbit Win64 Shipping -Project=`"$project`""
    if ($LASTEXITCODE) { throw 'Failed to collect the Orbit target headers.' }

    # Scope the exporter to this invocation. A normal UE build keeps its original manifest.
    $copy = Get-Content -Raw -LiteralPath $manifest | ConvertFrom-Json
    $copy.UhtPlugins = @("$exporter\bin\Release\net8.0\UhtExport.dll")
    $copy.ExternalDependenciesFile = "$output\Orbit.deps"
    $copy | ConvertTo-Json -Depth 32 -Compress | Set-Content -LiteralPath "$output\Orbit.uhtmanifest" -Encoding utf8NoBOM
    & $sdk $ubt @options $project "$output\Orbit.uhtmanifest" -OrbitSurface
    if ($LASTEXITCODE) { throw 'UHT failed to export the UMG bindings.' }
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
