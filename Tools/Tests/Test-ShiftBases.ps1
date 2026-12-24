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
$file = "$game/Managed/AShiftBasesProbe.cs"
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass]
public partial class UShiftSave : USaveGame
{
    [UProperty(17, BlueprintReadWrite = true)] public partial int SavePoints { get; set; }

    [UFunction]
    public virtual int Award(int points) => SavePoints += points;
}

[UClass]
public sealed partial class UShiftSaveChild : UShiftSave
{
    [UProperty(3, BlueprintReadWrite = true)] public partial int AwardScale { get; set; }

    public override int Award(int points) => base.Award(points * AwardScale);

    [UFunction]
    public int UpdatePair(int first, int second) => Award(first + second);
}

[UClass]
public sealed partial class AShiftBasesProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int BasesStage { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UShiftSave? BaseSave { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UShiftSaveChild? ActiveSave { get; set; }

    public override void BeginPlay()
    {
        BasesStage = -1;
        if (BaseSave != null || ActiveSave != null) return;
        var entry = World.NewObject<UShiftSaveChild>();
        BaseSave = entry;
        ActiveSave = entry;
        if (BaseSave is not { } parent || parent != entry || ActiveSave != entry ||
            parent.SavePoints != 17 || entry.AwardScale != 3 || parent.Award(2) != 23)
            return;
        BasesStage = 1;
    }

    [UFunction]
    public UShiftSaveChild? ReuseSave(UShiftSave? candidate, int bonus, out int result)
    {
        result = -1;
        if (candidate is not UShiftSaveChild child || candidate != BaseSave || child != ActiveSave)
            return null;
        result = candidate.Award(bonus);
        return child;
    }
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($Prepared) {
    throw 'Run Test-ShiftBases.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftBases ShiftBasesProbe ShiftBases -Prepared:$Prepared
$mode = 'Native'
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe $mode
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode USaveGame inheritance, typed object references and reflected calls in PIE. Reports are in $reports."
