#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(Mandatory, ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(Mandatory, ParameterSetName = 'Test')] [switch] $Prepared,
    [Parameter(ParameterSetName = 'Test')] [ValidateRange(4, 1800)] [int] $Seconds = 60,
    [Parameter(ParameterSetName = 'Test')] [ValidateRange(2, 20)] [int] $Rounds = 3
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject")) {
    throw 'Use a temporary PowerShiftManaged project under out/.'
}
if ($Seconds -lt $Rounds * 2) { throw 'Allow at least 2 seconds of exercise per PIE round.' }
$file = "$game/Managed/AShiftStressProbe.cs"
$source = @'
using System;
using System.Collections.Generic;
using System.IO;
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass]
public sealed partial class UShiftStressToken : UObject
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int Generation { get; set; }
}

[UClass]
public sealed partial class AShiftStressProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int StressStage { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int ScalarPulses { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial int[] StressItems { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial Dictionary<int, int> StressMap { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial HashSet<int> StressFlags { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial TWeakObjectPtr<UObject> StressRef { get; set; }

    [UProperty(VisibleInstanceOnly = true)] public partial UShiftStressToken? PinnedToken { get; set; }
    private UShiftStressToken? _pin;
    private readonly List<WeakReference<UShiftStressToken>> _retired = [];
    private int _awaitSweep;
    private static int _starts;
    private int _scalars, _frames, _depth, _collections;
    private long _allocated;
    private TWeakObjectPtr<UObject> _cached;
    private static string Trace => Environment.GetEnvironmentVariable("UNREALNET_STRESS_TRACE")!;

    private void Record(string phase) => File.AppendAllText(Trace,
        $"{Environment.ProcessId},{phase},{Id},{_scalars},{_frames},{_collections},{GC.GetTotalMemory(false)}," +
        $"{GC.CollectionCount(0)},{GC.CollectionCount(1)},{GC.CollectionCount(2)}\n");

    public override void BeginPlay()
    {
        // ActorId lives in the shared bindings assembly and does not retain the retired game assembly.
        if (++_starts != 1 || ScalarPulses != 0 || !StressRef.IsNull ||
            AppContext.GetData(Trace) is ActorId retired && (retired == Id || World.FindActor(retired) != null))
        {
            StressStage = -1;
            return;
        }
        _pin = World.NewObject<UShiftStressToken>();
        _pin.Generation = 42;
        PinnedToken = _pin;
        Record("Begin");
        StressStage = 1;
    }

    public override void Tick(float seconds)
    {
        if (_awaitSweep <= 0 || --_awaitSweep != 0) return;
        GC.Collect(2, GCCollectionMode.Forced, true);
        foreach (var weak in _retired)
            if (weak.TryGetTarget(out _)) { StressStage = -2; return; }
        _retired.Clear();
        if (_pin != PinnedToken || _pin?.Generation != 42) StressStage = -3;
        else StressStage++;
    }

    public override void EndPlay(int reason)
    {
        Record("End");
        AppContext.SetData(Trace, Id);
    }

    private readonly AActor[] _points = new AActor[128];
    private readonly FVector[] _positions = new FVector[128];

    [UFunction]
    public int MeasurePositions(int sample)
    {
        if (sample == 0)
        {
            for (int i = 0; i < _points.Length; i++)
                _points[i] = World.SpawnTargetPoint(new FVector(i + 1, 137, 513));
            World.GetActorLocations([], []);
            try { World.GetActorLocations(_points, _positions.AsSpan(1)); return -1; }
            catch (ArgumentException) { }
            World.GetActorLocations(_points, _positions);
            for (int i = 0; i < _points.Length; i++)
                if (_positions[i] != _points[i].GetActorLocation()) return -2;
            return _points.Length;
        }
        int sum = 0;
        int passes = Math.Abs(sample);
        for (int i = 0; i < passes; i++)
        {
            if (sample > 0) World.GetActorLocations(_points, _positions);
            else for (int j = 0; j < _points.Length; j++) _positions[j] = _points[j].GetActorLocation();
            foreach (var p in _positions) sum += (int)(p.X + 2 * p.Y + 3 * p.Z);
        }
        return sum;
    }

    [UFunction]
    public int MarkAllocation(int sample)
    {
        long now = GC.GetAllocatedBytesForCurrentThread();
        if (sample != 0) return checked((int)(now - _allocated));
        _allocated = now;
        return 0;
    }

    [UFunction]
    public int StressScalar(int sample)
    {
        if (sample != ScalarPulses + 1 || sample != ++_scalars) return -1;
        return ScalarPulses = sample;
    }

    [UFunction]
    public int StressFrame(int sample, int salt)
    {
        if (_depth != 0 || sample != _frames + 1 || salt != sample + 11) return -1;
        _depth = 1;
        int[] packet = [sample, salt];
        int response = NestedStress(sample, ref packet, out int proof);
        if (_depth != 2 || response != sample || proof != sample + salt ||
            packet.Length != 2 || packet[0] != salt || packet[1] != sample) return -2;
        _depth = 0;

        // Each operation crosses the property bridge. Check both live element access and whole-value copies.
        StressItems = packet;
        StressItemsLive.Add(proof);
        StressMap = new() { [sample] = salt };
        StressFlags = new() { sample };
        if (!StressMapLive.TryUpdate(sample, proof) || !StressFlagsLive.Add(salt) ||
            StressItemsLive[2] != proof || StressMapLive[sample] != proof || !StressFlagsLive.Contains(salt)) return -3;
        var items = StressItems;
        var map = StressMap;
        var flags = StressFlags;
        if (items.Length != 3 || items[0] != salt || items[1] != sample || items[2] != proof ||
            map.Count != 1 || !map.TryGetValue(sample, out int value) || value != proof ||
            flags.Count != 2 || !flags.Contains(sample) || !flags.Contains(salt)) return -4;
        return ++_frames;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial int NestedStress(int sample, ref int[] packet, out int proof);

    private int NestedStress_Implementation(int sample, ref int[] packet, out int proof)
    {
        proof = 0;
        if (_depth != 1 || packet.Length != 2 || packet[0] != sample || packet[1] != sample + 11) return -1;
        _depth = 2;
        proof = packet[0] + packet[1];
        packet = [packet[1], packet[0]];
        return sample;
    }

    [UFunction]
    public int ArmWeak(int sample)
    {
        if (!StressRef.IsNull || sample != _collections + 1) return -1;
        if (StressStage < 0 || sample > 1 && StressStage < 2) return -4;
        for (int i = 0; i < 4096; i++)
        {
            var temporary = World.NewObject<UShiftStressToken>();
            temporary.Generation = i;
            if (i % 128 == 0) _retired.Add(new(temporary));
        }
        var token = World.NewObject<UShiftStressToken>();
        token.Generation = sample;
        if (_cached.Get() != null) return -2;
        StressRef = new(token);
        _cached = StressRef;
        return _cached.IsValid() && _cached.Get() == token ? token.Generation : -3;
    }

    [UFunction]
    public int ClearWeak(int sample)
    {
        if (_cached.IsValid() || _cached.Get() != null || StressRef.IsValid() || StressRef.Get() != null) return -1;
        if (_pin != PinnedToken || _pin?.Generation != 42) return -3;
        _awaitSweep = 20;
        StressRef = default;
        return StressRef.IsNull && ++_collections == sample ? sample : -2;
    }
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($SeedOnly) {
    [IO.File]::WriteAllText($file, $source)
} else {
    throw 'Run Test-ShiftStress.ps1 -SeedOnly before prepare.'
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftStress ShiftStressProbe ShiftStress -Prepared
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
$trace = "$reports/lifecycle.csv"
$settings = @{ UNREALNET_STRESS_TRACE = $trace; UNREALNET_STRESS_SECONDS = "$Seconds"; UNREALNET_STRESS_ROUNDS = "$Rounds" }
$prior = @{}
try {
    foreach ($key in $settings.Keys) {
        $prior[$key] = [Environment]::GetEnvironmentVariable($key, 'Process')
        [Environment]::SetEnvironmentVariable($key, $settings[$key], 'Process')
    }
    Invoke-PowerShiftProbe 'Native'
} finally {
    foreach ($key in $prior.Keys) { [Environment]::SetEnvironmentVariable($key, $prior[$key], 'Process') }
}
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }

$index = Get-Content -LiteralPath "$reports/Native/index.json" -Raw | ConvertFrom-Json
$run = $index.tests | Where-Object fullTestPath -EQ 'UnrealNet.Editor.ShiftStress'
$measurements = @($run.entries.event.message | Where-Object { $_ -clike 'ShiftStressMetrics *' } |
    ForEach-Object { $_.Substring('ShiftStressMetrics '.Length) | ConvertFrom-Json -AsHashtable })
$events = @(Import-Csv -LiteralPath $trace -Header Process,Phase,Handle,Scalars,Frames,Collections,Heap,Gen0,Gen1,Gen2)
if ($measurements.Count -ne $Rounds -or $events.Count -ne 2 * $Rounds -or @($events.Process | Sort-Object -Unique).Count -ne 1) {
    throw "Expected $Rounds complete PIE sessions in one editor process. Inspect $reports."
}
$mounts = @()
for ($i = 0; $i -lt $Rounds; $i++) {
    $sample = $measurements[$i]
    $start = $events[2 * $i]
    $end = $events[2 * $i + 1]
    if ($sample.round -ne $i + 1 -or $start.Phase -cne 'Begin' -or $end.Phase -cne 'End' -or
        $start.Handle -cnotmatch '^[0-9A-F]{16}$' -or $start.Handle -cne $end.Handle -or
        [int]$start.Scalars -ne 0 -or [int]$start.Frames -ne 0 -or [int]$start.Collections -ne 0 -or
        [int]$end.Scalars -ne $sample.scalarCalls -or [int]$end.Frames -ne $sample.frameCalls -or
        [int]$end.Collections -ne $sample.weakCollections -or $sample.weakCollections -lt 2 -or
        $sample.scalarCalls -le 0 -or $sample.frameCalls -le 0 -or $sample.elapsedSeconds + 0.001 -lt $Seconds / $Rounds) {
        throw "Managed lifecycle and native counters disagree in round $($i + 1). Inspect $reports."
    }
    if ($sample.nativePositionNs -le 0 -or $sample.scalarPositionNs -le 0 -or $sample.batchPositionNs -le 0) {
        throw "Missing same-scene timings in round $($i+1)."
    }
    $sample.positionSpeedup = [Math]::Round($sample.scalarPositionNs / $sample.batchPositionNs, 3)
    $mounts += $start.Handle.Substring(0, 8)
    $sample.managedHeapStartBytes = [long]$start.Heap
    $sample.managedHeapEndBytes = [long]$end.Heap
    $sample.managedCollections = @(foreach ($gen in 'Gen0','Gen1','Gen2') { [int]$end.$gen - [int]$start.$gen })
    foreach ($work in 'scalar','frame') {
        $calls = $sample["$($work)Calls"]
        $sample["$($work)MicrosecondsPerCall"] = [Math]::Round(1e6 * $sample["$($work)Seconds"] / $calls, 3)
        $sample["$($work)ManagedBytesPerCall"] = [Math]::Round($sample["$($work)ManagedBytes"] / $calls, 2)
    }
}
if (@($mounts | Sort-Object -Unique).Count -ne $Rounds -or '00000000' -in $mounts) {
    throw "A world reused an actor handle generation. Inspect $trace."
}
$summary = [ordered]@{
    format = 1; requestedSeconds = $Seconds; rounds = $measurements
    scalarCalls = ($measurements.scalarCalls | Measure-Object -Sum).Sum
    frameCalls = ($measurements.frameCalls | Measure-Object -Sum).Sum
    weakCollections = ($measurements.weakCollections | Measure-Object -Sum).Sum
    transientObjects = 4096 * ($measurements.weakCollections | Measure-Object -Sum).Sum
}
$summary | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath "$reports/Stress.json" -Encoding utf8NoBOM
Write-Host "Verified $Rounds PIE sessions, $($summary.scalarCalls) scalar calls, $($summary.frameCalls) nested calls and $($summary.weakCollections) UE collections. See $reports/Stress.json."
