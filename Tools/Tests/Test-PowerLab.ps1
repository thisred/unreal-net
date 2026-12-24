#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [switch] $ReopenOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" PowerLab PowerLab Calibration -Prepared
$managed = "$game/Binaries/UnrealNet/Win64/Managed"
$source = "$game/Managed/APowerLab.cs"
$facility = "$game/Content/PowerShift"
$protected = @($source, "$facility/Calibration.umap", "$facility/Blueprints/BP_Calibration.uasset",
    "$facility/Blueprints/BP_Rules.uasset", "$facility/Blueprints/BP_Lift.uasset",
    "$game/Intermediate/UnrealNet/Facility.preview", "$managed/NativeTypes.json", "$managed/EditorTypes.json")
$before = (Get-FileHash -LiteralPath $protected).Hash

function Assert-PowerLabTypes {
    $active = (Get-Content -LiteralPath "$managed/EditorTypes.json" -Raw | ConvertFrom-Json).actors
    $prepared = (Get-Content -LiteralPath "$managed/NativeTypes.json" -Raw | ConvertFrom-Json).actors
    foreach ($type in 'APowerLab', 'APowerRules', 'APowerGate', 'AShiftController', 'AShiftPlayer') {
        $actor = @($active | Where-Object managedName -CEQ "PowerShiftManaged.$type")
        $original = @($prepared | Where-Object managedName -CEQ "PowerShiftManaged.$type")
        if ($actor.Count -ne 1 -or $original.Count -ne 1 -or $actor[0].nativeName -cne $type -or
            $actor[0].schema -cne $original[0].schema) {
            throw "$type does not have its prepared schema in both editor manifests."
        }
    }
    $lab = $active | Where-Object nativeName -CEQ APowerLab
    if ($lab.editorPreview.name -cne 'Facility' -or $lab.editorPreview.lightScaleProperty -cne 'LightScale' -or
        ($lab.actorClasses | Where-Object name -CEQ RulesClass).baseType -cne 'PowerShiftManaged.APowerRules' -or
        ($lab.actorClasses | Where-Object name -CEQ GateClass).baseType -cne 'PowerShiftManaged.APowerGate') {
        throw 'Incorrect PowerLab preview or class picker contracts.'
    }
    if (Compare-Object $before (Get-FileHash -LiteralPath $protected).Hash) {
        throw 'The source, original assets, preview or prepared manifests changed.'
    }
}

Assert-PowerLabTypes
if (!$ReopenOnly) {
    # Recover the exact original bytes if the editor exits between the two compiles.
    $bytes = [IO.File]::ReadAllBytes($source)
    $code = [IO.File]::ReadAllText($source)
    $old = 'private static ScenePreview Preview() => FacilityLayout.CreatePreview();'
    $new = 'private static ScenePreview Preview() { var p = FacilityLayout.CreatePreview(); ' +
        'p.AddPointLight(FTransform.Identity, new FLinearColor(1, 1, 1), 17, 400, 5, ' +
        'tag: "PowerLab.FactoryProbe"); return p; }'
    if (!$code.Contains($old)) { throw 'Expected the original APowerLab preview factory.' }
    try {
        Invoke-PowerShiftProbe Lab
    } finally {
        if ([IO.File]::ReadAllText($source) -ceq $code.Replace($old, $new)) {
            [IO.File]::WriteAllBytes($source, $bytes)
        }
    }
    Assert-PowerLabTypes
}
Invoke-PowerShiftProbe LabReopen
Assert-PowerLabTypes
Invoke-PowerShiftProbe Gameplay
$output = Get-Content -LiteralPath "$reports/Gameplay.log" -Raw
foreach ($message in 'POWER SHIFT FACILITY PASSED Editor','POWER SHIFT FACILITY PASSED PIE',
    'POWER SHIFT PLAYER PASSED','POWER SHIFT BLUEPRINT PASSED PIE','POWER SHIFT PASSED ') {
    if (!$output.Contains($message)) { throw "Missing '$message' from the UE Python checks. Inspect $reports/Gameplay.log." }
}
Assert-PowerLabTypes
Write-Host "Verified all five PowerShift types, original Calibration Blueprints, factory refresh, cold reopen and PIE. Reports: $reports"
