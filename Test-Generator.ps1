#requires -Version 7.2
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
Push-Location -LiteralPath $PSScriptRoot
try {
    $base = Join-Path $PSScriptRoot 'Intermediate/GeneratorCheck'
    $tool = "$PSScriptRoot/Tools/Generator/bin/Release/net11.0/Orbit.Generator.dll"
    $exporter = "$PSScriptRoot/Tools/ScriptExport/bin/Release/net11.0/Orbit.ScriptExport.dll"
    $header = 'Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h'
    $api = 'Tools/Generator/Api.json'
    $surface = 'Intermediate/Bindings/surface.json'
    $files = @('Managed/Bindings/OrbitBindings.g.cs', 'Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitGenerated.inl',
        'iOS/Probe/OrbitTable.inc')
    if (!(Test-Path $tool) -or !(Test-Path $surface) -or !(Test-Path $exporter)) { throw 'Run Generate.ps1 first.' }
    & dotnet $exporter --test
    if ($LASTEXITCODE) { throw 'Script export tests failed.' }
    & dotnet $exporter $base
    if ($LASTEXITCODE) { throw 'Could not regenerate script components.' }
    $expected = [IO.File]::ReadAllText("$PSScriptRoot/$header").ReplaceLineEndings("`n")
    $actual = [IO.File]::ReadAllText("$base/$header").ReplaceLineEndings("`n")
    if (!$expected.Equals($actual, [StringComparison]::Ordinal)) { throw "Output changed for $header" }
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
    $cases = @(
        @{ Owner = 'AActor'; Add = 'GetActorRightVector'; Unsupported = 'GetTransform'; Move = 'K2_SetActorLocation' },
        @{ Owner = 'USceneComponent'; Add = 'GetForwardVector'; Unsupported = 'GetRelativeTransform'; Move = 'K2_SetRelativeLocation' }
    )
    $ueOnly = 'AActor_|USceneComponent_|SpawnTargetPoint|ActorIsValid|DestroyActor|LoadActorClass|SpawnActor|FindSceneComponent|ComponentIsValid|GetActorClassPath|SetScriptSink|ReadScriptValue|WriteScriptValue|InvokeScriptEvent|CallParentDamage'
    foreach ($case in $cases) {
        $owner = $case.Owner
        $getter = $case.Add
        $spec = Get-Content -Raw $api | ConvertFrom-Json
        $spec.$owner = @($spec.$owner | Where-Object { $_ -ne $getter }) + $getter
        $spec | ConvertTo-Json -Depth 8 | Set-Content "$base/$api"
        & dotnet $tool $base
        if ($LASTEXITCODE -or !(Select-String -Path "$base/$($files[0])" -SimpleMatch "FVector $getter()" -Quiet) -or
            !(Select-String -Path "$base/$($files[1])" -SimpleMatch "Target->$getter()" -Quiet) -or
            (Select-String -Path "$base/$($files[2])" -Pattern $ueOnly -Quiet)) {
            throw "$owner generation failed or leaked a UE-only function into UIKit."
        }
        foreach ($bad in $case.Unsupported, $spec.$owner[0]) {
            $spec.$owner[-1] = $bad
            $spec | ConvertTo-Json -Depth 8 | Set-Content "$base/$api"
            $details = & dotnet $tool $base 2>&1 | Out-String
            if ($LASTEXITCODE -eq 0 -or $details -notmatch $bad) { throw "Unexpected result for $bad. $details" }
        }
        Copy-Item -LiteralPath $api -Destination "$base/$api" -Force
        $model = Get-Content -Raw $surface | ConvertFrom-Json
        $move = $model.methods | Where-Object { $_.owner -eq $owner -and $_.name -eq $case.Move }
        $move.args[2] = 'FHitResult'
        $model | ConvertTo-Json -Depth 8 | Set-Content "$base/$surface"
        $details = & dotnet $tool $base 2>&1 | Out-String
        if ($LASTEXITCODE -eq 0 -or $details -notmatch $case.Move) { throw "Ignored an out parameter mismatch. $details" }
        Copy-Item -LiteralPath $surface -Destination "$base/$surface" -Force
    }
    & dotnet $tool $base
    if ($LASTEXITCODE) { throw 'Could not regenerate bindings after restoring the UHT signature.' }
    foreach ($file in $files) {
        if ((Get-FileHash $file).Hash -ne (Get-FileHash "$base/$file").Hash) { throw "Failed to restore $file" }
    }
    Write-Host 'PASS  deterministic output, widget, actor and component extensions, UIKit isolation, invalid signatures and duplicates rejected.'
} finally { Pop-Location }
