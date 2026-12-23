#requires -Version 7.2
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false

function Assert-WorldCoverage($Root, $Model, $Spec, $Files) {
    $managed = Get-Content -Raw -LiteralPath "$Root/$($Files[0])"
    $native = Get-Content -Raw -LiteralPath "$Root/$($Files[1])"
    $probe = Get-Content -Raw -LiteralPath "$Root/$($Files[2])"
    $report = Get-Content -Raw -LiteralPath "$Root/$($Files[3])" | ConvertFrom-Json
    $page = Get-Content -Raw -LiteralPath "$Root/$($Files[4])"
    if (!$page.Contains((Get-Content -Raw -LiteralPath "$Root/$($Files[3])").Trim())) {
        throw 'Offline report does not contain the matching coverage data.'
    }
    if ($report.schema -cnotmatch '^[A-F0-9]{16}$' -or !$managed.Contains("0x$($report.schema)") -or
        !$native.Contains("0x$($report.schema)") -or !$probe.Contains("0x$($report.schema)")) {
        throw 'The coverage report and the three binding outputs disagree on the interface hash.'
    }

    $world = @($Model.methods | Where-Object { $_.owner -cin $Spec.'$auto' })
    $signatures = @($world | ForEach-Object { "$($_.owner) $($_.result) $($_.name)($($_.args -join ', '))" })
    $reported = @($report.methods | ForEach-Object { "$($_.owner) $($_.signature)" })
    if (!$signatures.Count -or $signatures.Count -ne $reported.Count -or
        (Compare-Object $signatures $reported -CaseSensitive)) {
        throw 'Coverage must account for every reflected world method, including overloads and exclusions.'
    }

    $slots = @([regex]::Matches($native, 'reinterpret_cast<FOrbitFunction>\(&(\w+)\)') | ForEach-Object { $_.Groups[1].Value })
    $ui = @([regex]::Matches($probe, 'reinterpret_cast<uintptr_t>\(&(\w+)\)') | ForEach-Object { $_.Groups[1].Value })
    $counts = [regex]::Matches($managed, 'internal const int FunctionCount = (\d+);')
    $adapters = [regex]::Matches($managed, 'internal const int \w+Slot = \d+;').Count
    if ($counts.Count -ne 2 -or !$ui.Count -or $ui.Count -ne [int]$counts[0].Groups[1].Value -or
        $slots.Count -ne $ui.Count + [int]$counts[1].Groups[1].Value -or
        ($ui -join ',') -cne ($slots[0..($ui.Count - 1)] -join ',') -or
        ($ui -cnotmatch '^(UWidget|UButton|UTextBlock|UProgressBar)_')) {
        throw 'UIKit must contain only the UI prefix of the UE function table.'
    }
    $next = $adapters
    foreach ($row in $report.methods | Sort-Object slot) {
        $key = "$($row.owner)_$($row.name)"
        if ($row.status -ceq 'skipped') {
            if ([string]::IsNullOrWhiteSpace($row.reason) -or $null -ne $row.slot -or $key -cin $slots) {
                throw "Skipped binding $key is missing a reason or leaked into the native table."
            }
            continue
        }
        $status = if ($row.name -cin $Spec.($row.owner)) { 'required' } else { 'automatic' }
        $proxy = if ($row.owner -ceq 'UActorComponent') { 'USceneComponent' } else { $row.owner }
        if ($row.status -cne $status -or $row.proxy -cne $proxy -or $row.slot -ne $next -or
            $slots[$ui.Count + $next] -cne $key) {
            throw "Wrong binding status, proxy or native slot for $key."
        }
        $start = $managed.IndexOf("partial class $proxy`n", [StringComparison]::Ordinal)
        if ($start -lt 0) { throw "Missing managed proxy $proxy." }
        $signature = "public $($row.declaration)`n"
        $member = $managed.IndexOf($signature, $start, [StringComparison]::Ordinal)
        if ($member -lt 0 -or $member -gt $managed.IndexOf("`n}", $start, [StringComparison]::Ordinal)) {
            throw "Missing managed signature for $key on $proxy."
        }
        $end = $managed.IndexOf("`n    }", $member, [StringComparison]::Ordinal)
        if ($managed.Substring($member, $end - $member) -cnotmatch "\($next[,)]") {
            throw "Managed method $key does not dispatch to slot $next."
        }
        $next++
    }
    if ($next -ne $slots.Count - $ui.Count) { throw 'Unreported native slots.' }
    $automatic = @($report.methods | Where-Object status -CEQ 'automatic' | ForEach-Object { "$($_.owner) $($_.declaration)" })
    foreach ($expected in 'AActor FTransform GetTransform()', 'USceneComponent FTransform GetRelativeTransform()',
        'UActorComponent void SetComponentTickEnabled(bool enabled)', 'UPrimitiveComponent float GetMass()') {
        if ($expected -cnotin $automatic) { throw "Missing automatic binding $expected." }
    }
    return $report
}

Push-Location -LiteralPath $PSScriptRoot
try {
    $base = Join-Path $PSScriptRoot 'Intermediate/GeneratorCheck'
    $tool = "$PSScriptRoot/Tools/Generator/bin/Release/net11.0/Orbit.Generator.dll"
    $exporter = "$PSScriptRoot/Tools/ScriptExport/bin/Release/net11.0/Orbit.ScriptExport.dll"
    $header = 'Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h'
    $api = 'Tools/Generator/Api.json'
    $surface = 'Intermediate/Bindings/surface.json'
    $files = @('Managed/Bindings/OrbitBindings.g.cs', 'Plugins/OrbitBridge/Source/OrbitBridge/Private/OrbitGenerated.inl',
        'iOS/Probe/OrbitTable.inc', 'out/Bindings/coverage.json', 'out/Bindings/index.html')
    if (!(Test-Path $tool) -or !(Test-Path $surface) -or !(Test-Path $exporter)) { throw 'Run Generate.ps1 first.' }
    & dotnet $exporter --test
    if ($LASTEXITCODE) { throw 'Script export tests failed.' }
    $invalid = New-Item -ItemType Directory -Force "$base/InvalidBindings"
    @'
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup>
    <TargetFramework>net11.0</TargetFramework>
    <Nullable>enable</Nullable>
  </PropertyGroup>
  <ItemGroup>
    <ProjectReference Include="../../../Managed/Contracts/Orbit.Contracts.csproj" />
    <ProjectReference Include="../../../Tools/BehaviorGenerator/Orbit.BehaviorGenerator.csproj"
                      OutputItemType="Analyzer" ReferenceOutputAssembly="false" />
  </ItemGroup>
</Project>
'@ | Set-Content "$invalid/Invalid.csproj"
    @'
using Orbit.Bindings;
using Orbit.Contracts;
namespace Invalid;

public sealed partial class ARejected : AActor
{
    [UProperty(BlueprintReadWrite = true)] public partial long[] WideArray { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial AActor RequiredActor { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial string? NullableText { get; set; }
    [UProperty(0, BlueprintReadWrite = true), OrbitProperty(0)] public partial int Duplicate { get; set; }
    [UDelegate] public partial int ReturnValue(int count);
    [UDelegate] public partial void WrongParameter(double count);
    [UDelegate] public partial void DelegateByRef(ref int count);
    [UFunction] public string UnsupportedInput(in int count) { return ""; }
    [UFunction] public string UnsupportedResult(string? label) { return ""; }
}
'@ | Set-Content "$invalid/Invalid.cs"
    $diagnostics = & dotnet build "$invalid/Invalid.csproj" -c Release 2>&1 | Out-String
    if (!$LASTEXITCODE) { throw 'Roslyn accepted unsupported live properties or delegates.' }
    foreach ($member in 'WideArray','RequiredActor','NullableText','Duplicate','ReturnValue','WrongParameter',
        'DelegateByRef','UnsupportedInput','UnsupportedResult') {
        if ($diagnostics -notmatch "ORBIT001: ${member}:") { throw "Missing diagnostic for $member. $diagnostics" }
    }
    Write-Host 'PASS  Roslyn rejected nine unsupported declarations before UHT.'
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
    $model = Get-Content -Raw $surface | ConvertFrom-Json
    $spec = Get-Content -Raw $api | ConvertFrom-Json
    $baseline = Assert-WorldCoverage $base $model $spec $files
    [array]::Reverse($model.methods)
    $model | ConvertTo-Json -Depth 8 | Set-Content "$base/$surface"
    & dotnet $tool $base
    if ($LASTEXITCODE) { throw 'Could not regenerate bindings after reversing UHT methods.' }
    foreach ($file in $files) {
        if ((Get-FileHash $file).Hash -ne (Get-FileHash "$base/$file").Hash) { throw "UHT method order changed $file" }
    }

    $template = $model.methods | Where-Object { $_.owner -ceq 'AActor' -and $_.name -ceq 'GetActorRelativeScale3D' }
    $added = $template.PSObject.Copy()
    $added.name = 'GetSyntheticScale'
    $unsupported = $template.PSObject.Copy()
    $unsupported.name = 'GetSyntheticUnsupported'
    $unsupported.result = 'FUnsupportedProbe'
    $first = $template.PSObject.Copy()
    $first.name = 'GetSyntheticOverload'
    $second = $first.PSObject.Copy()
    $second.args = @('bool')
    $second.parameterNames = @('bEnabled')
    $model.methods += @($added, $unsupported, $first, $second)
    $model | ConvertTo-Json -Depth 8 | Set-Content "$base/$surface"
    & dotnet $tool $base
    if ($LASTEXITCODE) { throw 'Automatic discovery failed on new or unsupported signatures.' }
    $changed = Assert-WorldCoverage $base $model $spec $files
    $generated = @($changed.methods | Where-Object name -CEQ $added.name)
    $skipped = @($changed.methods | Where-Object name -CEQ $unsupported.name)
    $overloaded = @($changed.methods | Where-Object name -CEQ $first.name)
    if ($changed.schema -ceq $baseline.schema -or $generated.Count -ne 1 -or $generated[0].status -cne 'automatic' -or
        $generated[0].declaration -cne 'FVector GetSyntheticScale()' -or
        !(Select-String -SimpleMatch -Path "$base/$($files[1])" -Pattern 'Target->GetSyntheticScale()' -Quiet) -or
        $skipped.Count -ne 1 -or $skipped[0].status -cne 'skipped' -or $skipped[0].reason -notmatch 'FUnsupportedProbe' -or
        $overloaded.Count -ne 2 -or ($overloaded.status -cne 'skipped') -or ($overloaded.reason -notmatch '重载')) {
        throw 'Expected one automatic binding and explained exclusions for unsupported or ambiguous signatures.'
    }
    Copy-Item -LiteralPath $surface -Destination "$base/$surface" -Force
    foreach ($owner in 'UWidget', 'AActor') {
        $spec = Get-Content -Raw $api | ConvertFrom-Json
        $spec.'$auto' += $owner
        $spec | ConvertTo-Json -Depth 8 | Set-Content "$base/$api"
        $details = & dotnet $tool $base 2>&1 | Out-String
        if (!$LASTEXITCODE -or $details -notmatch "automatic owner $owner") { throw "Invalid automatic owner accepted. $details" }
    }
    Write-Host 'PASS  world API coverage, native and C# slots, reverse UHT order, synthetic discovery and exclusion reasons.'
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
        @{ Owner = 'AActor'; Add = 'GetActorRelativeScale3D'; Unsupported = 'GetComponentsByTag'; Move = 'K2_SetActorLocation' },
        @{ Owner = 'USceneComponent'; Add = 'GetComponentVelocity'; Unsupported = 'GetAllSocketNames'; Move = 'K2_SetRelativeLocation' }
    )
    $ueOnly = 'AActor_|UActorComponent_|UPrimitiveComponent_|USceneComponent_|SpawnTargetPoint|ActorIsValid|DestroyActor|LoadActorClass|SpawnActor|FindSceneComponent|ComponentIsValid|GetActorClassPath|SetScriptSink|ReadScriptValue|WriteScriptValue|InvokeScriptEvent|CallParentDamage|TransferScriptValue|NewScriptFrame|DeleteScriptFrame|TransferScriptArgument|InvokeScriptFrame|ComponentIsPrimitive'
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
