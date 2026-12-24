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
$file = "$game/Managed/AShiftDataProbe.cs"
$source = @'
using System;
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass]
public sealed partial class UShiftConfig : UPrimaryDataAsset
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int Baseline { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FName ItemCode { get; set; }
}

[UStruct(DataTableRow = true)]
public partial struct FShiftPrice
{
    [UProperty] public int Amount { get; set; }
    [UProperty] public string Label { get; set; }
}

// The same member layout must not grant access to a row declared with a different type.
[UStruct(DataTableRow = true)]
public partial struct FShiftOtherPrice
{
    [UProperty] public int Amount { get; set; }
    [UProperty] public string Label { get; set; }
}

[UClass]
public sealed partial class AShiftDataProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int DataStage { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UShiftConfig? ActiveConfig { get; set; }

    public override void BeginPlay() => DataStage = ActiveConfig == null ? 1 : -1;

    [UFunction]
    public int ReadPrices(int expected)
    {
        DataStage = 2;
        var config = World.Load<UShiftConfig>("/Game/UnrealNet/Tests/DA_ShiftConfig.DA_ShiftConfig");
        if (config.ItemCode != new FName("Boost") || (ActiveConfig != null && ActiveConfig != config)) return -1;
        ActiveConfig = config;
        if (ActiveConfig != config) return -2;
        DataStage = 3;
        var table = World.Load<UDataTable>("/Game/UnrealNet/Tests/DT_ShiftPrices");
        FName[] names = table.GetRowNames();
        if (names.Length != 2 || Array.IndexOf(names, config.ItemCode) < 0 || Array.IndexOf(names, new FName("Coolant")) < 0)
            return -3;
        DataStage = 4;
        if (!table.TryGetRow<FShiftPrice>(config.ItemCode, out var price) ||
            price.Amount != expected || price.Label != "Power \u52a0\u901f") return -4;
        if (!table.TryGetRow<FShiftPrice>(new FName("coolant"), out var other) ||
            other.Amount != -9 || other.Label != "Tank") return -5;
        if (table.TryGetRow<FShiftPrice>(new FName("Missing"), out _)) return -6;

        DataStage = 5;
        try
        {
            table.TryGetRow<FShiftOtherPrice>(config.ItemCode, out _);
            return -7;
        }
        catch (InvalidCastException) { }

        DataStage = 6;
        return price.Amount + config.Baseline;
    }
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($Prepared) {
    throw 'Run Test-ShiftData.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftData ShiftDataProbe ShiftData -Prepared:$Prepared
$mode = 'Native'
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
$temporary = @("$game/Content/UnrealNet/Tests/DA_ShiftConfig.uasset", "$game/Content/UnrealNet/Tests/DT_ShiftPrices.uasset")
foreach ($path in $temporary) {
    if ([IO.File]::Exists($path)) { throw "Refusing to use $path." }
}
Invoke-PowerShiftProbe $mode
foreach ($path in $temporary) {
    if ([IO.File]::Exists($path)) { throw "Unexpected asset on disk at $path." }
}
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode UPrimaryDataAsset loading and typed DataTable rows in PIE. Reports are in $reports."
