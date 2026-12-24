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
$file = "$game/Managed/AShiftInterfacesProbe.cs"
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UInterface]
public interface IShiftPower
{
    [UFunction] int Charge(int units);
}

[UClass]
public sealed partial class AShiftRelay : AActor, IShiftPower
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int StoredCharge { get; set; }
    public override void BeginPlay() => StoredCharge = 10;
    [UFunction] public int Charge(int units) => StoredCharge += units;
}

[UClass]
public sealed partial class AShiftBooster : AActor, IShiftPower
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int StoredCharge { get; set; }
    public override void BeginPlay() => StoredCharge = 20;
    [UFunction] public int Charge(int units) => StoredCharge += 3 * units;
}

[UClass]
public sealed partial class AShiftInterfacesProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int InterfacesStage { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial TScriptInterface<IShiftPower> Target { get; set; }

    public override void BeginPlay() => InterfacesStage = Target.IsNull && Target.Get() == null ? 1 : -1;

    [UFunction]
    public int RouteCharge(AActor? source, int amount)
    {
        if (source == null)
        {
            Target = default;
            return Target.IsNull && Target.Get() == null ? 0 : -1;
        }
        IShiftPower? power = source.GetScript<AShiftRelay>();
        power ??= source.GetScript<AShiftBooster>();
        if (power == null) return -2;
        Target = new(power);
        return ApplyCharge(amount);
    }

    [UFunction]
    public int ApplyCharge(int amount) => Target.Get()?.Charge(amount) ?? -1;
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($Prepared) {
    throw 'Run Test-ShiftInterfaces.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftInterfaces ShiftInterfacesProbe ShiftInterfaces -Prepared:$Prepared
$mode = 'Native'
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe $mode
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode UInterface dispatch and TScriptInterface properties in PIE. Reports are in $reports."
