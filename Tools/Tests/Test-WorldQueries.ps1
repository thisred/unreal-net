#requires -Version 7.2
[CmdletBinding()]
param(
    [string] $Engine = (& "$PSScriptRoot/../CLI/DefaultEngine.ps1"),
    [switch] $InitOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$cli = Join-Path $root 'unreal-net.ps1'
$game = Join-Path $root "out/Queries-$([guid]::NewGuid().ToString('N').Substring(0,8))/QueryLab"
& $cli init $game -Engine $Engine

# Exercise the same automatic bindings as a new standalone game.
$projectApi = "$game/Managed/Api.json"
if (Test-Path -LiteralPath $projectApi) { throw "Expected a new game without $projectApi." }
# The scene fixture loads the engine cube at runtime. Keep it in the Shipping package.
Add-Content -LiteralPath "$game/Config/DefaultGame.ini" -Value '+DirectoriesToAlwaysCook=(Path="/Engine/BasicShapes")'
Add-Content -LiteralPath "$game/Config/DefaultGame.ini" -Value '+DirectoriesToAlwaysCook=(Path="/Engine/EngineFonts")'

# The disposable game drives real Enhanced Input events. No test assets, bindings or
# input settings are installed in the SDK, the FirstGame template or the user's game.
$project = "$game/QueryLab.uproject"
$descriptor = Get-Content -LiteralPath $project -Raw | ConvertFrom-Json
if (!($descriptor.Plugins | Where-Object Name -eq 'EnhancedInput')) {
    $descriptor.Plugins += [pscustomobject]@{ Name = 'EnhancedInput'; Enabled = $true }
    $descriptor | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $project -Encoding utf8NoBOM
}
$rules = "$game/Source/QueryLab/QueryLab.Build.cs"
$text = [IO.File]::ReadAllText($rules)
$anchor = 'PublicDependencyModuleNames.AddRange('
if (!$text.Contains($anchor)) { throw "Missing game module dependencies in $rules." }
$dependency = 'PrivateDependencyModuleNames.AddRange(new[] { "EnhancedInput", "InputCore" });'
[IO.File]::WriteAllText($rules, $text.Replace($anchor, "$dependency`n        $anchor"))
Copy-Item -LiteralPath "$PSScriptRoot/QueryLab.cpp" -Destination "$game/Source/QueryLab/QueryLab.cpp"
# UE must create and possess the C# player using only the generated game mode and project settings.
$settings = "$game/Config/DefaultEngine.ini"
$config = [IO.File]::ReadAllText($settings)
$maps = '[/Script/EngineSettings.GameMapsSettings]'
if (!$config.Contains($maps)) { throw "Missing GameMapsSettings in $settings." }
[IO.File]::WriteAllText($settings, $config.Replace($maps, "$maps`nGlobalDefaultGameMode=/Script/OrbitBridge.OrbitPlayerGameMode"))
@'
[/Script/Engine.InputSettings]
DefaultPlayerInputClass=/Script/EnhancedInput.EnhancedPlayerInput
DefaultInputComponentClass=/Script/EnhancedInput.EnhancedInputComponent
'@ | Set-Content -LiteralPath "$game/Config/DefaultInput.ini" -Encoding utf8NoBOM

# Verify each fixture before the template publishes its normal success row.
# Exceptions use the existing Beacon.csv error path, and verify checks both DLL reloads.
$beacon = "$game/Managed/AQueryLabBeacon.cs"
$source = [IO.File]::ReadAllText($beacon)
$property = '    [UProperty('
if ($source.Split($property, [StringSplitOptions]::None).Length -ne 2) { throw "Expected one property in $beacon." }
$components = @'
    [UProperty(VisibleInstanceOnly = true)]
    public partial UObject? RetainedAsset { get; set; }

    [DefaultComponent]
    public UBoxComponent Trigger { get; private set; } = null!;

    [DefaultComponent(Parent = nameof(Trigger))]
    public USceneComponent Marker { get; private set; } = null!;

    [DefaultComponent]
    public UPhysicsHandleComponent Grabber { get; private set; } = null!;

    [DefaultComponent(Parent = nameof(Marker))]
    public UInstancedStaticMeshComponent DisplayBatch { get; private set; } = null!;
'@
$source = $source.Replace($property, "$components`n`n$property")
$hook = 'await World.NextFrameAsync();'
if ($source.Split($hook, [StringSplitOptions]::None).Length -ne 2) { throw "Expected one frame wait in $beacon." }
Copy-Item -LiteralPath "$PSScriptRoot/WorldQueries.cs","$PSScriptRoot/PlayerProbes.cs" -Destination "$game/Managed"
[IO.File]::WriteAllText($beacon, $source.Replace($hook, "$hook`n            await WorldQueries.VerifyAsync(this);"))
if ($InitOnly) { return $game }

& $cli build $game -Engine $Engine
if (Test-Path -LiteralPath $projectApi) { throw "Build unexpectedly created $projectApi." }
$coverage = Get-Content -LiteralPath "$game/out/Bindings/coverage.json" -Raw | ConvertFrom-Json
$automatic = foreach ($row in $coverage.methods) {
    if ($row.status -eq 'automatic' -and $null -ne $row.slot) { "$($row.owner).$($row.name)" }
}
foreach ($member in 'UMovementComponent.StopMovementImmediately', 'UCharacterMovementComponent.MaxAcceleration',
                    'UCapsuleComponent.SetCapsuleSize', 'USphereComponent.SetSphereRadius', 'USpringArmComponent.TargetArmLength',
                    'UInstancedStaticMeshComponent.AddInstance', 'UInstancedStaticMeshComponent.AddInstances',
                    'UInstancedStaticMeshComponent.GetInstanceTransform', 'UInstancedStaticMeshComponent.RemoveInstances',
                    'UInstancedStaticMeshComponent.BatchUpdateInstancesTransforms', 'UInstancedStaticMeshComponent.GetInstancesOverlappingBox',
                    'UTextRenderComponent.K2_SetText', 'UTextRenderComponent.SetTextRenderColor') {
    if ($member -cnotin $automatic) { throw "Missing automatic binding for $member in the coverage report." }
}
& $cli verify $game -Engine $Engine
Write-Host "PASS V1 -> V2 -> V1 player classes, automatic component methods and properties without Managed/Api.json, queries, default components, overlap events, Enhanced Input and physics handle. Report at $game/out/Verify.json"
