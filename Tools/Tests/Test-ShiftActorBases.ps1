#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(Mandatory, ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(Mandatory, ParameterSetName = 'Clean')] [switch] $Clean,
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
using Roots = Orbit.Bindings.Native.Engine.Bases;
using UE = Orbit.Bindings.Native.Engine;

namespace PowerShiftManaged;

[UClass]
public sealed partial class AShiftAutoJumper : Roots.ACharacter
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int JumpChecks { get; set; }
    public override bool Override_CanJumpInternal()
    {
        _ = base.Override_CanJumpInternal();
        ++JumpChecks;
        return true;
    }
}

[UClass]
public sealed partial class AShiftAutoTarget : Roots.ATargetPoint
{
    [UProperty(4, BlueprintReadWrite = true)] public partial int MarkerLevel { get; set; }
    public override void BeginPlay() => MarkerLevel += 3;
}

[UClass]
public sealed partial class UShiftAutoEffect : Orbit.Bindings.Native.GameplayAbilities.Bases.UGameplayEffect
{
    [UProperty(56, BlueprintReadWrite = true)] public partial int EffectProbeId { get; set; }
}

[UClass]
public sealed partial class UShiftAutoCurve : Roots.UCurveFloat
{
    [UProperty(11, BlueprintReadWrite = true)] public partial int SampleIndex { get; set; }
}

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
    [UProperty(0, BlueprintReadWrite = true)] public partial int SeenPanel { get; set; }
    public override float Override_GetLifeSpan() => base.Override_GetLifeSpan() + 17.25f;
    [UProperty(0, BlueprintReadWrite = true)] public partial int ParentChecks { get; set; }
    public override void Override_SetLifeSpan(float seconds)
    {
        if (seconds != 40) { base.Override_SetLifeSpan(seconds); return; }
        try { _ = base.Override_GetLifeSpan(); }
        catch (System.InvalidOperationException) { ParentChecks++; }
        base.Override_SetLifeSpan(seconds + 5);
        try { base.Override_SetLifeSpan(120); }
        catch (System.InvalidOperationException) { ParentChecks++; }
    }
    public override void Override_ReceiveActorBeginOverlap(AActor? otherActor)
    {
        if (otherActor != null && otherActor.Id == World.FindActorByTag("Shift.Panel")?.Id) SeenPanel++;
    }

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
        if (World.NewObject<UShiftAutoEffect>().EffectProbeId != 56) return -4;
        var curve = World.NewObject<UShiftAutoCurve>();
        if (curve.SampleIndex != 11 || new UE.UCurveFloatProxy(curve).GetFloatValue(0) != 0) return -2;
        var marker = World.SpawnActor<AShiftAutoTarget>(new FVector(31, -22, 600));
        if (marker.GetScript<AShiftAutoTarget>()?.MarkerLevel != 7) return -3;
        marker.Destroy();
        var jumper = World.SpawnActor<AShiftAutoJumper>(new FVector(75, 25, 600));
        var behavior = jumper.GetScript<AShiftAutoJumper>();
        if (behavior == null) return -5;
        int before = behavior.JumpChecks;
        if (!new UE.ACharacterProxy(jumper).CanJump() || behavior.JumpChecks != before + 1) return -6;
        jumper.Destroy();
        LensAngle += amount;
        lens.SetFieldOfView(LensAngle);
        return LensAngle;
    }
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
    if ($Clean) { Remove-Item -LiteralPath $file; return }
} elseif ($Clean) {
    return
} elseif ($Prepared) {
    throw 'Run Test-ShiftActorBases.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftActorBases ShiftActorBasesProbe ShiftActorBases -Prepared:$Prepared
$baseDeclarations = [IO.File]::ReadAllText("$game/Plugins/OrbitBridge/Source/OrbitBridge/Public/OrbitScriptTypes.h")
foreach ($expected in 'AShiftAutoTarget : public ATargetPoint', 'UShiftAutoCurve : public UCurveFloat',
        '#include "Curves/CurveFloat.h"', '#include "Engine/TargetPoint.h"', '// OrbitBaseModule Engine',
        '// OrbitBaseModule GameplayAbilities', '// OrbitBasePlugin GameplayAbilities',
        'UShiftAutoEffect : public UGameplayEffect') {
    if (!$baseDeclarations.Contains($expected)) { throw "Missing native root declaration $expected." }
}
$descriptor = Get-Content -LiteralPath "$game/Plugins/OrbitBridge/OrbitBridge.uplugin" -Raw | ConvertFrom-Json
if ($descriptor.Plugins.Name -notcontains 'GameplayAbilities') { throw 'Missing automatic gameplay ability plugin dependency.' }
if ($baseDeclarations -match 'UFUNCTION[^\n]*\r?\n\s*\w+\s+Override_') { throw 'An inherited UE function was redeclared.' }
$mode = 'Native'
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe $mode
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode static mesh and camera roots, components, inheritance and reflected calls in PIE. Reports are in $reports."
