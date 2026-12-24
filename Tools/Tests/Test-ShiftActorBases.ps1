#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(Mandatory, ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(Mandatory, ParameterSetName = 'Test')] [switch] $Prepared
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject")) {
    throw 'Use a temporary PowerShiftManaged project under out/.'
}
$file = "$game/Managed/AShiftActorBasesProbe.cs"
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass, ActorDefaults(Tags = new[] { "Shift.Panel" }, TickGroup = ScriptTickGroup.PrePhysics)]
public partial class AShiftPanel : AStaticMeshActor
{
    [UProperty(4, BlueprintReadWrite = true)] public partial int PanelLevel { get; set; }
    [DefaultComponent] public USceneComponent PanelHint { get; private set; } = null!;

    public override void BeginPlay()
    {
        if (GetRootComponent() is not UStaticMeshComponent mesh ||
            FindSceneComponent("StaticMeshComponent0") != mesh || PanelHint.GetAttachParent() != mesh ||
            mesh.GetStaticMesh() == null)
        {
            PanelLevel = -1;
            return;
        }
        mesh.AddComponentTag("Shift.Panel.Live");
        PanelLevel += 10;
    }

    [UFunction] public virtual int PulsePanel(int amount) => PanelLevel += amount;
}

[UClass]
public sealed partial class AShiftPoweredPanel : AShiftPanel
{
    [UProperty(3, BlueprintReadWrite = true)] public partial int PanelGain { get; set; }
    public override int PulsePanel(int amount) => base.PulsePanel(amount * PanelGain);
}

[UClass, ActorDefaults(Tags = new[] { "Shift.Lens" }, TickGroup = ScriptTickGroup.PostPhysics)]
public sealed partial class AShiftActorBasesProbe : ACameraActor
{
    [UProperty(80, BlueprintReadWrite = true)] public partial int LensAngle { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int LensReady { get; set; }

    public override void BeginPlay()
    {
        if (GetRootComponent() is not { } root || FindSceneComponent("SceneComponent") != root ||
            FindSceneComponent("CameraComponent") is not UCameraComponent lens || lens.GetAttachParent() != root)
        {
            LensReady = -1;
            return;
        }
        lens.SetFieldOfView(LensAngle);
        LensReady = 1;
    }

    [UFunction]
    public int AdjustLens(int amount)
    {
        if (FindSceneComponent("CameraComponent") is not UCameraComponent lens) return -1;
        LensAngle += amount;
        lens.SetFieldOfView(LensAngle);
        return LensAngle;
    }
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($Prepared) {
    throw 'Run Test-ShiftActorBases.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftActorBases ShiftActorBasesProbe ShiftActorBases -Prepared:$Prepared
$mode = 'Native'
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe $mode
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode static mesh and camera roots, components, inheritance and reflected calls in PIE. Reports are in $reports."
