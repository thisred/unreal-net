#requires -Version 7.2
[CmdletBinding()]
param(
    [Alias('Project')] [string] $Destination,
    [Alias('Sdk')] [string] $SdkRoot = "$PSScriptRoot/../..",
    [string] $Engine,
    [switch] $InitOnly,
    [switch] $Editor
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$sdk = (Get-Item -LiteralPath $SdkRoot).FullName
$cli = "$sdk/unreal-net.ps1"
if (!$Engine) { $Engine = & "$sdk/Tools/CLI/DefaultEngine.ps1" }
if (!$Destination) { $Destination = "$sdk/out/Objects-$([guid]::NewGuid().ToString('N').Substring(0,8))/ObjectLab" }
$game = [IO.Path]::TrimEndingDirectorySeparator($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination))
if (Test-Path -LiteralPath $game) { throw "Expected a new directory: $game" }
$name = [IO.Path]::GetFileName($game)
& $cli init $game -Engine $Engine

# The actor holds the native object through a UE property. Each DLL must materialize
# its own UFriendState proxy, even when V1 is loaded again after V2.
@'
using Orbit.Bindings;
using Orbit.Contracts;

namespace __GAME__;

[UClass]
public sealed partial class UFriendState : UObject
{
    [UProperty(17, BlueprintReadWrite = true)]
    public partial int Reputation { get; set; }

    [UProperty(0.25f, BlueprintReadWrite = true)]
    public partial float Affinity { get; set; }

    [UProperty(true, BlueprintReadWrite = true)]
    public partial bool Online { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial string FriendLabel { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial int[] FriendIds { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial FVector MeetingPoint { get; set; }

    [UProperty(VisibleInstanceOnly = true)]
    public partial AActor? Requester { get; set; }

    [UProperty(VisibleInstanceOnly = true)]
    public partial UObject? RelatedState { get; set; }

    // Deliberately managed only. The new proxy must start clean after each reload.
    internal int ProxyVisit { get; set; }

    internal void VerifyDefaults()
    {
        if (Reputation != 17 || Affinity != 0.25f || !Online || FriendLabel != string.Empty ||
            FriendIds.Length != 0 || MeetingPoint != default || Requester != null || RelatedState != null)
            throw new InvalidOperationException("Unexpected UFriendState defaults.");
    }

    internal void RecordVisit(AActor actor, int visit)
    {
        ProxyVisit = visit;
        Reputation = 100 + visit;
        Affinity = -0.5f * visit;
        Online = visit % 2 == 0;
        FriendLabel = $"好友 {visit} {GetPathName()}";
        FriendIds = [visit, -17, 42];
        MeetingPoint = new FVector(visit, -2.5, 3.75);
        Requester = actor;
        RelatedState = this;
    }

    internal void VerifyVisit(AActor actor, int visit)
    {
        if (Reputation != 100 + visit || Affinity != -0.5f * visit || Online != (visit % 2 == 0) ||
            FriendLabel != $"好友 {visit} {GetPathName()}" || !FriendIds.SequenceEqual(new[] { visit, -17, 42 }) ||
            MeetingPoint != new FVector(visit, -2.5, 3.75) || Requester?.Id != actor.Id ||
            !ReferenceEquals(RelatedState, this))
            throw new InvalidOperationException($"UFriendState lost native state from visit {visit}.");
    }
}
'@.Replace('__GAME__', $name) | Set-Content -LiteralPath "$game/Managed/UFriendState.cs" -Encoding utf8NoBOM

# Run before the template moves the actor and emits its success row to Beacon.csv.
$beacon = "$game/Managed/A${name}Beacon.cs"
$source = [IO.File]::ReadAllText($beacon)
$property = '    [UProperty('
$hook = 'await World.NextFrameAsync();'
foreach ($anchor in $property, $hook) {
    if ($source.Split($anchor, [StringSplitOptions]::None).Length -ne 2) { throw "Expected one '$anchor' in $beacon." }
}
$probe = @'
    [UProperty(VisibleInstanceOnly = true)]
    public partial UObject? RetainedState { get; set; }

    private void CheckRecovery()
    {
        var state = RetainedState as UFriendState ?? throw new InvalidOperationException("Missing recovery proxy.");
        state.VerifyVisit(this, DistanceMoved == 10 ? 1 : 2);
        ExpectBlocked(() => state.Reputation = 0);
        ExpectBlocked(() => state.FriendLabel = "rejected");
        ExpectBlocked(() => World.NewObject<UFriendState>());

        static void ExpectBlocked(Action operation)
        {
            try { operation(); }
            catch (InvalidOperationException) { return; }
            throw new InvalidOperationException("UObject mutation during recovery.");
        }
    }

    private void VerifyFriendState()
    {
        int visit = DistanceMoved switch
        {
            0 => 1, 10 => 2, 35 => 3,
            _ => throw new InvalidOperationException("Unexpected Beacon state.")
        };
        UFriendState state;
        if (visit == 1)
        {
            if (RetainedState != null) throw new InvalidOperationException("New world reused an old friend.");
            state = World.NewObject<UFriendState>();
            state.VerifyDefaults();
            RetainedState = state;
        }
        else
        {
            state = RetainedState as UFriendState ??
                throw new InvalidOperationException("Missing UFriendState proxy from the current DLL.");
            state.VerifyVisit(this, visit - 1);
        }

        if (!state.IsValid() || state.GetClassPath() != "/Script/OrbitBridge.FriendState" ||
            string.IsNullOrEmpty(state.GetPathName()) || state.ProxyVisit != 0)
            throw new InvalidOperationException("Invalid UFriendState class, path or stale managed proxy.");
        state.RecordVisit(this, visit);
        if (RetainedState is not UFriendState again || !ReferenceEquals(state, again) || again.ProxyVisit != visit)
            throw new InvalidOperationException("UFriendState proxy was not reused in this DLL.");
        again.VerifyVisit(this, visit);
    }
'@
$source = $source.Replace($property, "$probe`n`n$property")
$reload = '_ = AdvanceAsync("OnReload");'
if (!$source.Contains($reload)) { throw "Missing reload hook in $beacon." }
$source = $source.Replace($reload, "CheckRecovery();`n        $reload")
[IO.File]::WriteAllText($beacon, $source.Replace($hook, "$hook`n            VerifyFriendState();"))
if ($InitOnly) { return $game }

if (!$Editor) {
    & $cli build $game -Engine $Engine
    & $cli verify $game -Engine $Engine
    Write-Host "PASS Shipping UFriendState V1 -> V2 -> V1. Report at $game/out/Verify.json"
    return
}

& $cli prepare $game -Engine $Engine
$test = 'UnrealNet.Editor.PlayReload'
$report = "$game/out/ManagedObjects"
$log = "$report.log"
$flags = @("$game/$name.uproject", '-unattended', '-nop4', '-nosound', '-NullRHI', '-NoSplash', '-NoAutoSave', '-NoLiveCoding',
    "-ExecCmds=Automation RunTests $test", '-TestExit=Automation Test Queue Empty', "-ReportExportPath=$report",
    '-stdout', '-FullStdOutLogOutput')
& "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" @flags *> $log
if ($LASTEXITCODE -or ![IO.File]::Exists("$report/index.json")) { throw "PIE did not complete. Inspect $log." }
$results = Get-Content -LiteralPath "$report/index.json" -Raw | ConvertFrom-Json
$run = @($results.tests | Where-Object fullTestPath -EQ $test)
$trace = "$game/Binaries/UnrealNet/Win64/Beacon.csv"
if ($run.Count -ne 1 -or $run[0].state -ne 'Success' -or $run[0].errors -or $run[0].warnings) {
    throw "PIE failed. Inspect $trace and $log."
}
$rows = @(Get-Content -LiteralPath $trace | ConvertFrom-Csv -Header PID,Phase,Version,Actor,Class,Start,End,BeforeX,AfterX,Distance)
if ($rows.Count -ne 4 -or ($rows.Distance -join ',') -cne '10,35,45,10' -or ($rows.Version -join ',') -cne '1,2,1,1') {
    throw "Incomplete PIE reload and restart. Inspect $trace."
}
Write-Host "PASS PIE UFriendState V1 -> V2 -> V1 and a fresh world. Report at $report/index.json"
