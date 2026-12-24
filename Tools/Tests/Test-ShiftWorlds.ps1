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
$file = "$game/Managed/AShiftWorldsProbe.cs"
$source = @'
using System;
using System.IO;
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass, ActorDefaults(Tags = new[] { "Shift.Worlds.Active" })]
public sealed partial class AShiftWorldsProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int PeerRole { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int WorldTicks { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int WorldPoints { get; set; }

    // These must be distinct in each collectible game assembly and reset on the next PIE run.
    private static int _starts;
    private static int _points;
    private int _role, _round, _ticks;
    private static string Trace => Environment.GetEnvironmentVariable("UNREALNET_WORLDS_TRACE")!;
    private static string Slot(int role) => Trace + "/peer/" + role;

    private void Record(string kind) =>
        File.AppendAllText(Trace, $"{Environment.ProcessId},{_round},{_role},{kind},{Id},{_ticks}\n");

    public override void BeginPlay()
    {
        var local = World.GetPlayerController();
        if (local == null || !local.IsLocalController() || ++_starts != 1 || _points != 0)
        {
            PeerRole = -1;
            return;
        }
        _role = local.HasAuthority() ? 1 : 2;
        _round = 1;
        // Only share the immutable SDK handle through AppContext, never a world or a game object.
        if (AppContext.GetData(Slot(_role) + "/retired") is ActorId retired)
        {
            if (retired == Id || World.FindActor(retired) != null)
            {
                PeerRole = -2;
                return;
            }
            AppContext.SetData(Slot(_role) + "/retired", null);
            _round = 2;
        }
        AppContext.SetData(Slot(_role), Id);
        _points = 100 * _role + _round;
        PeerRole = _role;
        Record("Begin");
    }

    public override void Tick(float deltaSeconds)
    {
        if (_role == 0 || PeerRole < 0) return;
        if (World.FindActorByTag("Shift.Worlds.Active")?.Id != Id || World.FindActor(Id)?.Id != Id ||
            World.GetPlayerController()?.HasAuthority() != (_role == 1))
        {
            PeerRole = -3;
            return;
        }
        WorldTicks = ++_ticks;
        WorldPoints = _points;
    }

    [UFunction]
    public int AdjustPoints(int delta)
    {
        if (AppContext.GetData(Slot(3 - _role)) is not ActorId peer || peer == Id || World.FindActor(peer) != null)
            return -1;
        return _points += delta;
    }

    public override void EndPlay(int reason)
    {
        if (_role == 0) return;
        Record("End");
        AppContext.SetData(Slot(_role), null);
        if (_round == 1) AppContext.SetData(Slot(_role) + "/retired", Id);
    }
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($Prepared) {
    throw 'Run Test-ShiftWorlds.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftWorlds ShiftWorldsProbe ShiftWorlds -Prepared:$Prepared
$mode = 'Native'
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
$trace = "$reports/worlds.csv"
$previous = [Environment]::GetEnvironmentVariable('UNREALNET_WORLDS_TRACE', 'Process')
try {
    [Environment]::SetEnvironmentVariable('UNREALNET_WORLDS_TRACE', $trace, 'Process')
    Invoke-PowerShiftProbe $mode
} finally {
    [Environment]::SetEnvironmentVariable('UNREALNET_WORLDS_TRACE', $previous, 'Process')
}
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
$events = @(Import-Csv -LiteralPath $trace -Header Process,Round,Role,Event,Handle,Ticks)
if ($events.Count -ne 8 -or @($events.Process | Sort-Object -Unique).Count -ne 1) {
    throw "Expected exactly four Begin/End pairs in one editor process. Inspect $trace."
}
$mounts = @()
foreach ($round in 1,2) {
    foreach ($role in 1,2) {
        $pair = @($events | Where-Object { $_.Round -eq $round -and $_.Role -eq $role })
        if ($pair.Count -ne 2 -or $pair[0].Event -cne 'Begin' -or $pair[1].Event -cne 'End' -or
            $pair[0].Handle -cnotmatch '^[0-9A-F]{16}$' -or $pair[0].Handle -cne $pair[1].Handle -or
            [int]$pair[0].Ticks -ne 0 -or [int]$pair[1].Ticks -lt 4) {
            throw "Wrong lifecycle for round $round and role $role. Inspect $trace."
        }
        $mounts += $pair[0].Handle.Substring(0, 8)
    }
}
if (@($mounts | Sort-Object -Unique).Count -ne 4 -or '00000000' -in $mounts) {
    throw "A world reused an actor handle generation. Inspect $trace."
}
Write-Host "Verified two listen-server and client PIE sessions with independent managed worlds. Reports are in $reports."
