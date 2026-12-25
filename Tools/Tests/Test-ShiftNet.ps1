#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(ParameterSetName = 'Test')] [switch] $Prepared,
    [Parameter(Mandatory, ParameterSetName = 'Cold')] [switch] $ReopenOnly
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject")) {
    throw 'Use a temporary PowerShiftManaged project under out/.'
}
$file = "$game/Managed/AShiftNetProbe.cs"
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass]
public sealed partial class AShiftNetMesh : AStaticMeshActor { }

[UClass]
public sealed partial class AShiftNetProbe : ACameraActor
{
    [UProperty(0, BlueprintReadWrite = true, Replicated = true, Condition = LifetimeCondition.SkipOwner)]
    public partial int ObserverToken { get; set; }

    [UProperty(0, BlueprintReadWrite = true, Replicated = true, Condition = LifetimeCondition.OwnerOnly)]
    public partial int RoundToken { get; set; }

    [UProperty(0, BlueprintReadWrite = true, ReplicatedUsing = nameof(OnRep_Score))]
    public partial int Score { get; set; }

    // Local-only observations. These must never be copied to the opposite endpoint.
    [UProperty(0, BlueprintReadWrite = true)] public partial int RpcStage { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int NotifyCount { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int ClientReceipt { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int BroadcastReceipt { get; set; }

    private bool _started;

    public override void BeginPlay()
    {
        if (RpcStage != 0) { RpcStage = -1; return; }
        _started = true;
        if (HasAuthority())
        {
            RpcStage = 1;
            ObserverToken = 71;
            RoundToken = 17;
            Score = 13;
        }
        else RpcStage = 2;
    }

    [UFunction]
    public void OnRep_Score()
    {
        if (!_started || HasAuthority() || NotifyCount > 1 || Score != (NotifyCount == 0 ? 13 : 41))
        {
            RpcStage = -2;
            return;
        }
        NotifyCount++;
    }

    public override void Tick(float deltaSeconds)
    {
        if (!_started || HasAuthority()) return;
        if (RpcStage == 2 && NotifyCount == 1 && Score == 13 && RoundToken == 17)
        {
            RpcStage = 4;
            SubmitScore(19, .5f);
        }
        // The second replication and both RPCs may arrive in any order.
        if (RpcStage == 4 && NotifyCount == 2 && Score == 41 && RoundToken == 26 &&
            ClientReceipt == 52 && BroadcastReceipt == 60)
        {
            RpcStage = 5;
            ConfirmScore(Score);
        }
    }

    [UFunction(Server = true, Reliable = true)]
    public partial void SubmitScore(int token, float scale);
    private void SubmitScore_Implementation(int token, float scale)
    {
        if (!HasAuthority() || RpcStage != 1 || token != 19 || scale != .5f) { RpcStage = -3; return; }
        RpcStage = 3;
        RoundToken = token + 7;
        Score = 41;
        ReplyScore(Score + 11);
        BroadcastScore(Score + 19);
    }

    [UFunction(Client = true, Reliable = true)]
    public partial void ReplyScore(int value);
    private void ReplyScore_Implementation(int value)
    {
        if (HasAuthority() || RpcStage != 4 || ClientReceipt != 0 || value != 52) { RpcStage = -4; return; }
        ClientReceipt = value;
    }

    [UFunction(NetMulticast = true, Reliable = true)]
    public partial void BroadcastScore(int value);
    private void BroadcastScore_Implementation(int value)
    {
        if (RpcStage != (HasAuthority() ? 3 : 4) || BroadcastReceipt != 0 || value != 60) { RpcStage = -5; return; }
        BroadcastReceipt = value;
    }

    [UFunction(Server = true, Reliable = true)]
    public partial void ConfirmScore(int value);
    private void ConfirmScore_Implementation(int value)
    {
        if (!HasAuthority() || RpcStage != 3 || value != 41 || BroadcastReceipt != 60) { RpcStage = -6; return; }
        RpcStage = 6;
    }
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($Prepared -or $ReopenOnly) {
    throw 'Run this probe with -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftNet ShiftNetProbe ShiftNet -Prepared:$Prepared
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
if ($Prepared) {
    Invoke-PowerShiftProbe Native
} else {
    $generated = @($snapshot, "$assets/Generated/CS_ShiftNetProbe.uasset", "$assets/BP_ShiftNetProbe.uasset")
    if (!$ReopenOnly) {
        foreach ($path in $generated) {
            if (Test-Path -LiteralPath $path) { throw "Refusing to overwrite $path. Use -ReopenOnly for a saved probe." }
        }
        Invoke-PowerShiftProbe Dynamic
    }
    $actor = (Get-Content -LiteralPath $snapshot -Raw | ConvertFrom-Json).actors[0]
    $flags = @($actor.fields | Where-Object { $_.PSObject.Properties['replicated'] -and $_.replicated })
    $notify = @($flags | Where-Object name -CEQ 'Score')
    $rpcs = @($actor.functions | Where-Object kind -CIn 'Server','Client','NetMulticast')
    if ($actor.managedName -cne 'PowerShiftManaged.AShiftNetProbe' -or $actor.actorBase -cne 'CameraActor' -or $flags.Count -ne 3 -or
        ($flags | Where-Object name -CEQ 'RoundToken').condition -ne 2 -or
        ($flags | Where-Object name -CEQ 'ObserverToken').condition -ne 3 -or
        'RoundToken' -cnotin $flags.name -or $notify.Count -ne 1 -or $notify[0].replicatedUsing -cne 'OnRep_Score' -or
        $rpcs.Count -ne 4 -or @($rpcs | Where-Object { !$_.reliable }).Count -ne 0) {
        throw "Invalid network schema in $snapshot."
    }
    $layout = (Get-FileHash -LiteralPath $generated).Hash
    Invoke-PowerShiftProbe Reopen
    if (Compare-Object $layout (Get-FileHash -LiteralPath $generated).Hash) { throw 'Cold reopen changed the network assets.' }
}
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified replicated fields, RepNotify and all three RPC directions in two PIE worlds. Reports are in $reports."
