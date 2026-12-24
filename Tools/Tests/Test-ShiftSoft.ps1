#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(ParameterSetName = 'Test')] [switch] $Prepared
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject")) {
    throw 'Use a temporary PowerShiftManaged project under out/.'
}
$file = "$game/Managed/AShiftSoftProbe.cs"
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass]
public sealed partial class AShiftSoftProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int SoftStage { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial TSoftObjectPtr<UObject> ProbeAsset { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial TSoftClassPtr<AActor> ProbeActor { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial TSoftObjectPtr<UStaticMesh> ProbeMesh { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial TSoftClassPtr<AShiftSoftProbe> ProbeSubclass { get; set; }

    public override void BeginPlay() => SoftStage = 1;

    [UFunction]
    public TSoftClassPtr<AActor> VerifySoft(TSoftObjectPtr<UObject> asset, TSoftClassPtr<AActor> actorType,
        ref TSoftObjectPtr<UObject> previous, out TSoftClassPtr<AActor> echoed)
    {
        echoed = default;
        SoftStage = 2;
        if (previous.Path != ProbeAsset.Path || asset.IsNull != actorType.IsNull)
            return default;

        const string mesh = "/Engine/BasicShapes/Cube.Cube";
        const string subclass = "/Game/PowerShift/Optional/BP_SoftProbe.BP_SoftProbe_C";
        ProbeAsset = asset.IsNull ? default : TSoftObjectPtr<UObject>.FromPath(asset.Path);
        ProbeActor = actorType.IsNull ? default : TSoftClassPtr<AActor>.FromPath(actorType.Path);
        ProbeMesh = asset.IsNull ? default : TSoftObjectPtr<UStaticMesh>.FromPath(mesh);
        ProbeSubclass = asset.IsNull ? default : TSoftClassPtr<AShiftSoftProbe>.FromPath(subclass);
        if (ProbeAsset != asset || ProbeActor != actorType || ProbeMesh.IsNull != asset.IsNull ||
            ProbeSubclass.IsNull != asset.IsNull || (!asset.IsNull && (ProbeMesh.Path != mesh || ProbeSubclass.Path != subclass)))
            return default;

        SoftStage = 3;
        var result = EchoSoft(ProbeAsset, ProbeActor, ref previous, out echoed);
        if (SoftStage == 4 && result == asset && previous == asset && echoed == actorType)
            SoftStage = 5;
        return echoed;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial TSoftObjectPtr<UObject> EchoSoft(TSoftObjectPtr<UObject> sourceAsset, TSoftClassPtr<AActor> sourceType,
        ref TSoftObjectPtr<UObject> mirror, out TSoftClassPtr<AActor> delivered);

    private TSoftObjectPtr<UObject> EchoSoft_Implementation(TSoftObjectPtr<UObject> sourceAsset,
        TSoftClassPtr<AActor> sourceType, ref TSoftObjectPtr<UObject> mirror, out TSoftClassPtr<AActor> delivered)
    {
        if (SoftStage == 3 && sourceAsset == ProbeAsset && sourceType == ProbeActor) SoftStage = 4;
        mirror = sourceAsset;
        delivered = sourceType;
        return sourceAsset;
    }
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($Prepared) {
    throw 'Run Test-ShiftSoft.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftSoft ShiftSoftProbe ShiftSoft -Prepared:$Prepared
$mode = if ($Prepared) { 'Native' } else { 'Dynamic' }
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe $mode
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode soft object and class references, unloaded paths and Blueprint events in PIE. Reports are in $reports."
