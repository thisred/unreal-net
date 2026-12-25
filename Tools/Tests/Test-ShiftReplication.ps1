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
$file = "$game/Managed/AShiftReplicationProbe.cs"
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass]
public sealed partial class UShiftCounter : UActorComponent
{
    [UProperty(4, BlueprintReadWrite = true, ReplicatedUsing = nameof(OnRep_Units))]
    public partial int Units { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int LastOld { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int Notices { get; set; }

    [UFunction]
    public void OnRep_Units(int previous)
    {
        LastOld = previous;
        Notices++;
    }
}

[UClass]
public sealed partial class UShiftWallet : UObject
{
    [UProperty(5, BlueprintReadWrite = true, ReplicatedUsing = nameof(OnRep_Balance))]
    public partial int Balance { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int LastOld { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int Notices { get; set; }

    [UFunction]
    public void OnRep_Balance(int previous)
    {
        LastOld = previous;
        Notices++;
    }
}

[UStruct]
public struct FShiftLine
{
    [UProperty] public int EntryId { get; set; }
    [UProperty] public int Units { get; set; }
}

[UClass]
public sealed partial class AShiftReplicationProbe : AActor
{
    [UProperty(Replicated = true)] public partial FShiftLine Summary { get; set; }
    [UProperty(Replicated = true, FastArrayKey = nameof(FShiftLine.EntryId))]
    public partial FShiftLine[] Lines { get; set; }

    [DefaultComponent] public UShiftCounter Counter { get; private set; } = null!;
    [UProperty(BlueprintReadWrite = true, Replicated = true)] public partial UShiftWallet? Record { get; set; }

    [UProperty(3, BlueprintReadWrite = true, ReplicatedUsing = nameof(OnRep_Score))]
    public partial int Score { get; set; }
    [UProperty(0, BlueprintReadWrite = true, Replicated = true, Condition = LifetimeCondition.SkipOwner)]
    public partial int OthersOnly { get; set; }
    [UProperty(0, BlueprintReadWrite = true, Replicated = true, Condition = LifetimeCondition.InitialOnly)]
    public partial int OpeningValue { get; set; }
    [UProperty(0, BlueprintReadWrite = true, Replicated = true, Condition = LifetimeCondition.OwnerOnly)]
    public partial int OwnerCode { get; set; }

    [UProperty(0, BlueprintReadWrite = true)] public partial int LastOld { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int Notices { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int RepStep { get; set; }

    [UFunction]
    public void OnRep_Score(int previous)
    {
        LastOld = previous;
        Notices++;
    }

    private void SetValues(UShiftWallet wallet, int offset)
    {
        Summary = new FShiftLine { EntryId = 1, Units = offset };
        Lines = [Summary, new FShiftLine { EntryId = offset, Units = offset + 1 },
            new FShiftLine { EntryId = 2, Units = 7 }];
        Score = offset + 3;
        Counter.Units = offset + 4;
        wallet.Balance = offset + 5;
        OthersOnly = offset + 6;
        OpeningValue = offset + 7;
        OwnerCode = offset + 8;
    }

    public override void BeginPlay()
    {
        if (!HasAuthority()) { RepStep = 2; return; }
        var wallet = CreateReplicatedSubobject<UShiftWallet>();
        Record = wallet;
        if (Record != wallet || Score != 3 || Counter.Units != 4 || wallet.Balance != 5) { RepStep = -1; return; }
        SetValues(wallet, 10);
        if (GetType().GetProperty("LinesLive") != null) { RepStep = -3; return; }
        try { Lines = [Summary, Summary]; RepStep = -4; return; }
        catch (ArgumentException) { if (Lines.Length != 3) { RepStep = -5; return; } }
        RepStep = 1;
    }

    public override void Tick(float deltaSeconds)
    {
        if (HasAuthority()) return;
        if (RepStep == 6 && Record == null && OwnerCode == 99 && Lines.Length == 0) { RepStep = 8; return; }
        if (RepStep is not (2 or 4) || Record is not { } wallet) return;
        int count = RepStep == 2 ? 1 : 2;
        if (Notices < count || Counter.Notices < count || wallet.Notices < count || OwnerCode != (count == 1 ? 18 : 38))
            return;
        int step = count == 1 ? 10 : 30;
        var items = Lines;
        if (Summary.EntryId != 1 || Summary.Units != step || items.Length != 3 ||
            !items.Any(i => i.EntryId == 1 && i.Units == step) ||
            !items.Any(i => i.EntryId == step && i.Units == step + 1) ||
            !items.Any(i => i.EntryId == 2 && i.Units == 7)) return;
        int old = count == 1 ? 0 : 10;
        if (Notices != count || Counter.Notices != count || wallet.Notices != count ||
            LastOld != old + 3 || Counter.LastOld != old + 4 || wallet.LastOld != old + 5 ||
            OthersOnly != 0 || OpeningValue != 17)
        {
            RepStep = -2;
            return;
        }
        RepStep = count == 1 ? 4 : 6;
    }

    [UFunction]
    public int AdvanceLedger(int offset)
    {
        if (!HasAuthority() || RepStep != 1 || Record is not { } wallet) return -1;
        SetValues(wallet, offset);
        RepStep = 3;
        return Score + Counter.Units + wallet.Balance;
    }

    [UFunction]
    public int RemoveWallet(int marker)
    {
        if (!HasAuthority() || RepStep != 3 || Record is not { } wallet) return -1;
        Lines = [];
        RemoveReplicatedSubobject(wallet);
        Record = null;
        OwnerCode = marker;
        RepStep = 5;
        return Record == null ? marker : -2;
    }
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($Prepared) {
    throw 'Run Test-ShiftReplication.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftReplication ShiftReplicationProbe ShiftReplication -Prepared:$Prepared
$mode = 'Native'
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe $mode
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode struct, FastArray, component and subobject replication, old values, conditions and removal in PIE. Reports are in $reports."
