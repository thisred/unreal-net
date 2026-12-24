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
$file = "$game/Managed/AShiftClassesProbe.cs"
$source = @'
using System;
using Orbit.Bindings;
using Orbit.Contracts;
using TargetGate = PowerShiftManaged.AShiftClassesProbe;

namespace PowerShiftManaged;

[UClass]
public sealed partial class AShiftClassesProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int ClassesStage { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial TSubclassOf<AActor> WideChoice { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial TSubclassOf<TargetGate> RestrictedChoice { get; set; }

    public override void BeginPlay() => ClassesStage = 1;

    [UFunction]
    public TSubclassOf<TargetGate> VerifyClasses(TSubclassOf<TargetGate> candidate, TSubclassOf<AActor> broad,
        ref TSubclassOf<AActor> previous, out TSubclassOf<TargetGate> echoed)
    {
        echoed = default;
        ClassesStage = 2;
        if (previous != WideChoice || candidate.IsNull != broad.IsNull ||
            (!broad.IsNull && broad.Path != "/Game/PowerShift/Blueprints/BP_Lift.BP_Lift_C"))
            return default;

        RestrictedChoice = TSubclassOf<TargetGate>.Of<TargetGate>();
        if (RestrictedChoice.IsNull || !RestrictedChoice.Path.StartsWith("/", StringComparison.Ordinal))
            return default;
        WideChoice = broad;
        RestrictedChoice = candidate;
        ClassesStage = 3;
        if (WideChoice != broad || RestrictedChoice != candidate)
            return default;

        // BP_Rules is already loaded by BP_Calibration. Failure must not clear the previous choice.
        var wrong = TSubclassOf<TargetGate>.FromPath("/Game/PowerShift/Blueprints/BP_Rules.BP_Rules_C");
        try
        {
            RestrictedChoice = wrong;
            return default;
        }
        catch (ArgumentException) { }
        if (RestrictedChoice != candidate) return default;

        ClassesStage = 4;
        var result = EchoClass(RestrictedChoice, ref previous, out echoed);
        if (ClassesStage == 5 && result == candidate && previous == broad && echoed == candidate)
            ClassesStage = 6;
        return result;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial TSubclassOf<TargetGate> EchoClass(TSubclassOf<TargetGate> choice,
        ref TSubclassOf<AActor> mirror, out TSubclassOf<TargetGate> delivered);

    private TSubclassOf<TargetGate> EchoClass_Implementation(TSubclassOf<TargetGate> choice,
        ref TSubclassOf<AActor> mirror, out TSubclassOf<TargetGate> delivered)
    {
        if (ClassesStage == 4 && choice == RestrictedChoice) ClassesStage = 5;
        mirror = WideChoice;
        delivered = choice;
        return choice;
    }
}
'@
# BP_Lift derives from the prepared APowerGate. A new dynamic class has a distinct UE identity,
# so test the live self-reference there and the existing BP_Lift through the AActor selector.
$dynamicSource = $source
if ($SeedOnly -or $Prepared) {
    $source = $source.Replace('using TargetGate = PowerShiftManaged.AShiftClassesProbe;',
                              'using TargetGate = PowerShiftManaged.APowerGate;')
}
if ([IO.File]::Exists($file)) {
    $old = [IO.File]::ReadAllText($file)
    if ($old -cne $source) {
        if (!$SeedOnly -or $old -cne $dynamicSource) { throw "Refusing to replace $file." }
        [IO.File]::WriteAllText($file, $source)
    }
} elseif ($Prepared) {
    throw 'Run Test-ShiftClasses.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftClasses ShiftClassesProbe ShiftClasses -Prepared:$Prepared
$mode = if ($Prepared) { 'Native' } else { 'Dynamic' }
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe $mode
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode class references, Blueprint events and class constraints in PIE. Reports are in $reports."
