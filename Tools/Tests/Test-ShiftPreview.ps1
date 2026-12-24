#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [switch] $ReopenOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftPreview ShiftPreviewProbe ShiftPreviewDefaults
$saved += "$game/Intermediate/UnrealNet/PreviewRoot.preview"

if (!$ReopenOnly) {
    foreach ($path in $saved) {
        if (Test-Path -LiteralPath $path) { throw "Refusing to overwrite the existing probe: $path" }
    }
    $source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass, ActorDefaults(RootName = "PreviewRoot")]
public sealed partial class AShiftPreviewProbe : AActor
{
    [UProperty(1f, BlueprintReadWrite = true)]
    public partial float LightScale { get; set; }

    [DefaultComponent] public USceneComponent Marker { get; private set; } = null!;

    [EditorPreview("PreviewRoot", LightScaleProperty = nameof(LightScale))]
    private static ScenePreview Preview()
    {
        const float power = 125;
        const int offset = 25;
        var preview = new ScenePreview("ShiftProbePart");
        int pivot = preview.AddPivot(FTransform.Identity, tag: "Rig");
        preview.AddMesh(FTransform.Identity with { Translation = new(offset, 0, 0) },
            "/Engine/BasicShapes/Cube.Cube", parent: pivot, tag: "Block");
        preview.AddPointLight(FTransform.Identity with { Translation = new(0, 0, 120) },
            new(1, .8f, .6f), power, 400, 5, parent: pivot, tag: "Lamp");
        return preview;
    }
}
'@
    [IO.File]::WriteAllText($file, $source)
    Invoke-PowerShiftProbe Preview
}

$actor = (Get-Content -LiteralPath $snapshot -Raw | ConvertFrom-Json).actors[0]
if ($actor.managedName -cne 'PowerShiftManaged.AShiftPreviewProbe' -or
    $actor.editorPreview.name -cne 'PreviewRoot' -or $actor.editorPreview.lightScaleProperty -cne 'LightScale') {
    throw "Incorrect editor preview saved in $snapshot."
}
$before = (Get-FileHash -LiteralPath $saved).Hash
# A rejected factory must not publish partially generated files or replace the module.
$live = "$game/Binaries/UnrealNet/Win64/Managed"
$published = @("$live/Orbit.Game.dll","$live/EditorTypes.json","$game/Intermediate/UnrealNet/Facility.preview")
$hash = (Get-FileHash -LiteralPath $published).Hash
$original = [IO.File]::ReadAllBytes($file)
$id = [guid]::NewGuid().ToString('N')
try {
    $invalid = [IO.File]::ReadAllText($file).Replace('return preview;', 'throw new System.InvalidOperationException("Preview rejection probe");')
    [IO.File]::WriteAllText($file, $invalid)
    $log = & "$PSHOME/pwsh.exe" -NoProfile -NonInteractive -File "$PSScriptRoot/../../unreal-net.ps1" compile $game -Candidate $id 2>&1
    if (!$LASTEXITCODE -or !($log -match 'Preview rejection probe')) { throw "Expected a rejected preview. $log" }
} finally {
    [IO.File]::WriteAllBytes($file, $original)
}
if (Compare-Object $hash (Get-FileHash -LiteralPath $published).Hash) { throw 'Rejected preview modified active files.' }
Invoke-PowerShiftProbe PreviewReopen
if (Compare-Object $before (Get-FileHash -LiteralPath $saved).Hash) { throw 'Reopening changed the saved probe or preview.' }
Write-Host "Verified the PowerShift preview, light scale, automatic refresh and cold reopen. Reports: $reports"
