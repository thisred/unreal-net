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
    $spec = Get-Content -Raw $api | ConvertFrom-Json
    $spec.AActor = @($spec.AActor | Where-Object { $_ -ne 'GetActorRightVector' }) + 'GetActorRightVector'
    $spec | ConvertTo-Json -Depth 8 | Set-Content "$base/$api"
    & dotnet $tool $base
    if ($LASTEXITCODE -or !(Select-String -Path "$base/$($files[0])" -SimpleMatch 'FVector GetActorRightVector()' -Quiet) -or
        !(Select-String -Path "$base/$($files[1])" -SimpleMatch 'Target->GetActorRightVector()' -Quiet) -or
        (Select-String -Path "$base/$($files[2])" -Pattern 'AActor_|SpawnTargetPoint' -Quiet)) {
        throw 'AActor generation failed or leaked a UE-only function into UIKit.'
    }
    foreach ($bad in 'GetTransform', 'GetActorScale3D') {
        $spec.AActor[-1] = $bad
        $spec | ConvertTo-Json -Depth 8 | Set-Content "$base/$api"
        $details = & dotnet $tool $base 2>&1 | Out-String
        if ($LASTEXITCODE -eq 0 -or $details -notmatch $bad) { throw "Unexpected result for $bad. $details" }
    }
    Copy-Item -LiteralPath $api -Destination "$base/$api" -Force
    $model = Get-Content -Raw $surface | ConvertFrom-Json
    $move = $model.methods | Where-Object { $_.owner -eq 'AActor' -and $_.name -eq 'K2_SetActorLocation' }
    $move.args[2] = 'FHitResult'
    $model | ConvertTo-Json -Depth 8 | Set-Content "$base/$surface"
    $details = & dotnet $tool $base 2>&1 | Out-String
    if ($LASTEXITCODE -eq 0 -or $details -notmatch 'K2_SetActorLocation') { throw "Ignored an out parameter mismatch. $details" }
    Copy-Item -LiteralPath $surface -Destination "$base/$surface" -Force
    & dotnet $tool $base
    if ($LASTEXITCODE) { throw 'Could not regenerate bindings after restoring the UHT signature.' }
    foreach ($file in $files) {
        if ((Get-FileHash $file).Hash -ne (Get-FileHash "$base/$file").Hash) { throw "Failed to restore $file" }
    }
    Write-Host 'PASS  deterministic output, widget and actor extensions, UIKit isolation, invalid signatures and duplicates rejected.'
} finally { Pop-Location }
