#requires -Version 7.2
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
Push-Location -LiteralPath $PSScriptRoot
try {
    $base = Join-Path $PSScriptRoot 'Intermediate/GeneratorCheck'
    $tool = "$PSScriptRoot/Tools/Generator/bin/Release/net11.0/Orbit.Generator.dll"
    $api = 'Tools/Generator/Api.json'
    $surface = 'Intermediate/Bindings/surface.json'
    $files = @('Managed/Bindings/OrbitBindings.g.cs', 'Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitGenerated.inl',
        'iOS/Probe/OrbitTable.inc')
    if (!(Test-Path $tool) -or !(Test-Path $surface)) { throw 'Run Generate.ps1 first.' }
    foreach ($file in @($api, $surface) + $files) {
        New-Item -ItemType Directory -Path (Split-Path -Parent "$base/$file") -Force | Out-Null
    }
    Copy-Item -LiteralPath $api -Destination "$base/$api" -Force
    Copy-Item -LiteralPath $surface -Destination "$base/$surface" -Force
    & dotnet $tool $base
    if ($LASTEXITCODE) { throw 'Could not regenerate bindings.' }
    foreach ($file in $files) {
        if ((Get-FileHash $file).Hash -ne (Get-FileHash "$base/$file").Hash) { throw "Output changed for $file" }
    }
    $spec = Get-Content -Raw $api | ConvertFrom-Json
    $spec.UWidget = @($spec.UWidget | Where-Object { $_ -ne 'IsHovered' }) + 'IsHovered'
    $spec | ConvertTo-Json -Depth 8 | Set-Content "$base/$api"
    & dotnet $tool $base
    if ($LASTEXITCODE -or !(Select-String -Path "$base/$($files[0])" -SimpleMatch 'bool IsHovered' -Quiet) -or
        !(Select-String -Path "$base/$($files[1])" -SimpleMatch 'Target->IsHovered' -Quiet)) {
        throw 'Adding UWidget.IsHovered did not produce both wrappers.'
    }
    foreach ($bad in 'NotAFunction', 'GetVisibility') {
        $spec.UWidget[-1] = $bad
        $spec | ConvertTo-Json -Depth 8 | Set-Content "$base/$api"
        $details = & dotnet $tool $base 2>&1 | Out-String
        if ($LASTEXITCODE -eq 0 -or $details -notmatch $bad) { throw "Unexpected result for $bad. $details" }
    }
    Write-Host 'PASS  deterministic output, IsHovered added, missing member and unsupported signature rejected.'
} finally { Pop-Location }
