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
if (!$Destination) { $Destination = "$sdk/out/Components-$([guid]::NewGuid().ToString('N').Substring(0,8))/ComponentLab" }
$game = [IO.Path]::TrimEndingDirectorySeparator($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination))
if (Test-Path -LiteralPath $game) { throw "Expected a new directory: $game" }
$name = [IO.Path]::GetFileName($game)
& $cli init $game -Engine $Engine

@'
using Orbit.Bindings;
using Orbit.Contracts;

namespace __GAME__;

[UStruct]
public struct FBeaconCircuit
{
    [UProperty] public UPowerSource? Supply { get; set; }
    [UProperty] public UBeaconPart?[] Nodes { get; set; }
}

[UClass]
public sealed partial class UBeaconPanel : UObject
{
    [UProperty(BlueprintReadWrite = true)] public partial UBeaconDisplay? Screen { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial FBeaconCircuit Circuit { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial Dictionary<int, UBeaconDisplay?> Screens { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial HashSet<UPowerSource?> Sources { get; set; }

    [UFunction(BlueprintNativeEvent = true)]
    public partial UPowerSource? ExchangeSupply(UPowerSource? next, ref UBeaconPart? selected,
        out UBeaconDisplay? output, FBeaconCircuit incoming, Dictionary<int, UBeaconDisplay?> choices,
        HashSet<UPowerSource?> available, out UBeaconPart?[] snapshot);

    private UPowerSource? ExchangeSupply_Implementation(UPowerSource? next, ref UBeaconPart? selected,
        out UBeaconDisplay? output, FBeaconCircuit circuit, Dictionary<int, UBeaconDisplay?> screens,
        HashSet<UPowerSource?> sources, out UBeaconPart?[] snapshot)
    {
        if (circuit.Supply != next || screens[1] != Screen || screens[0] != null || !sources.SetEquals(Sources))
            throw new InvalidDataException("Lost typed component arguments.");
        snapshot = [selected, ..circuit.Nodes];
        selected = Screen;
        output = next == null ? null : screens[1];
        return next;
    }
}

// Each new DLL gets fresh counters. The values seen by OnReload must come from the UE properties.
internal sealed class ComponentVisit
{
    internal int Starts, Reloads, Ticks, Ends;
    internal int Recovered = -1;

    internal void Check(string name, int previous, int expectedValue)
    {
        if (Starts != (previous == 0 ? 1 : 0) || Reloads != (previous == 0 ? 0 : 1) ||
            Recovered != (previous == 0 ? -1 : expectedValue) || Ticks == 0 || Ends != 0)
            throw new InvalidOperationException(
                $"{name} visit {previous + 1}: starts={Starts}, reloads={Reloads}, recovered={Recovered}, ticks={Ticks}, ends={Ends}.");
    }
}

[UClass]
public abstract partial class UPowerSource : UActorComponent
{
    [UProperty(17, BlueprintReadWrite = true)] public partial int Charge { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UBeaconPart? PoweredPart { get; set; }
    [UDelegate] public partial void ChargeChanged(int amount);
    [UFunction(BlueprintNativeEvent = true)] public partial string ReadPowerLabel(string prefix, ref int amount);

    protected virtual string ReadPowerLabel_Implementation(string prefix, ref int amount)
    {
        amount += Charge;
        return $"{prefix}/{Charge}";
    }

    internal readonly ComponentVisit Visit = new();
    public override void BeginPlay() => Visit.Starts++;
    public override void Tick(float deltaSeconds) => Visit.Ticks++;
    public override void OnReload() { Visit.Reloads++; Visit.Recovered = Charge; }
    public override void EndPlay(int reason) => Visit.Ends++;
}

[UClass]
public sealed partial class UBeaconBattery : UPowerSource
{
    [UProperty(3, BlueprintReadWrite = true)] public partial int Gain { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int LastRoute { get; set; }
    [UDelegate] public partial void PowerRouted(UPowerSource? supply, UBeaconPart? part);

    [UFunction]
    public void ReceiveRoute(UPowerSource? supply, UBeaconPart? part) =>
        LastRoute = supply == this && part is UBeaconSignal && part == PoweredPart ? GameEntry.Revision : -1;

    // A Blueprint override passes the typed array to PickPart and returns a typed scalar.
    [UFunction] public UBeaconPart? RequestPart(UBeaconPart? candidate) => ChoosePart([null, candidate]);
    [UFunction(BlueprintImplementableEvent = true)] public partial UBeaconPart? ChoosePart(UBeaconPart?[] choices);
    [UFunction] public UBeaconPart? PickPart(UBeaconPart?[] choices) =>
        choices is [null, UBeaconDisplay display] ? display : null;

    [UFunction(BlueprintNativeEvent = true)] public partial int AmplifyReading(int input);

    private int AmplifyReading_Implementation(int input) => input + Gain + 100 * GameEntry.Revision;

    protected override string ReadPowerLabel_Implementation(string prefix, ref int amount)
    {
        var label = base.ReadPowerLabel_Implementation(prefix, ref amount);
        amount = AmplifyReading(amount);
        PowerRouted(this, PoweredPart);
        return label + "/battery";
    }
}

[UClass]
public abstract partial class UBeaconPart : USceneComponent
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int VisitStamp { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UPowerSource? Supply { get; set; }

    internal readonly ComponentVisit Visit = new();
    public override void BeginPlay() => Visit.Starts++;
    public override void Tick(float deltaSeconds) => Visit.Ticks++;
    public override void OnReload() { Visit.Reloads++; Visit.Recovered = VisitStamp; }
    public override void EndPlay(int reason) => Visit.Ends++;

    internal void Advance(int previous, int step)
    {
        Visit.Check(GetType().Name, previous, previous * step);
        if (VisitStamp != previous * step)
            throw new InvalidOperationException($"Lost the UE property on {GetType().Name}.");
        VisitStamp += step;
    }
}

[UClass] public sealed class UBeaconArm : UBeaconPart { }
[UClass] public class UBeaconDisplay : UBeaconPart { }
[UClass] public sealed class UBeaconSignal : UBeaconDisplay { }
'@.Replace('__GAME__', $name) | Set-Content -LiteralPath "$game/Managed/BeaconComponents.cs" -Encoding utf8NoBOM

# Keep the template's trace, movement and error handling. The actor stores the dynamic component's
# stable ID in shared state so a lookup after reload cannot accidentally accept a new component.
$beacon = "$game/Managed/A${name}Beacon.cs"
$source = [IO.File]::ReadAllText($beacon)
$declaration = "public sealed partial class A${name}Beacon : AActor"
$property = '    [UProperty('
$start = 'ulong start = World.FrameNumber;'
$frame = 'await World.NextFrameAsync();'
foreach ($anchor in $declaration, $property, $start, $frame) {
    if ($source.Split($anchor, [StringSplitOptions]::None).Length -ne 2) { throw "Expected one '$anchor' in $beacon." }
}
$probe = @'
    [DefaultComponent] public UBeaconBattery Battery { get; private set; } = null!;
    [DefaultComponent] public USceneComponent Pivot { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(Pivot))] public UBeaconArm Arm { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(Arm))] public UBeaconDisplay Display { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(Display))] public USceneComponent Tip { get; private set; } = null!;
    [UProperty(BlueprintReadWrite = true)] public partial UPowerSource? RemoteSupply { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UBeaconPart?[] ConnectedParts { get; set; }
    [UProperty(VisibleInstanceOnly = true)] public partial UBeaconPanel? Panel { get; set; }

    private void BindCircuit(UBeaconSignal signal)
    {
        if (RemoteSupply != null || Panel != null || ConnectedParts.Length != 0 || Battery.PoweredPart != null)
            throw new InvalidDataException("Non-empty component defaults.");
        var other = World.SpawnTargetPoint(new FVector(50, 0, 0));
        var remote = other.AddComponent<UBeaconBattery>();
        RemoteSupply = remote;
        Battery.PoweredPart = signal;
        signal.Supply = remote;
        ConnectedParts = [Arm, null];
        ConnectedPartsLive.Add(signal);
        Panel = World.NewObject<UBeaconPanel>();
        Panel.Screen = signal;
        Panel.Circuit = new FBeaconCircuit { Supply = Battery, Nodes = [Display, null] };
        Panel.CircuitLive.Nodes.Add(Arm);
        Panel.Screens = new() { [0] = null };
        Panel.ScreensLive.Set(1, signal);
        Panel.Sources = [null, remote];
        if (!Panel.SourcesLive.Add(Battery) || Panel.SourcesLive.Add(Battery))
            throw new InvalidDataException("Duplicate component in a live set.");

        // A bridge caller bypassing C# type checks must not replace the last valid value.
        try { WriteComponentReference(nameof(RemoteSupply), Arm); throw new InvalidDataException("Accepted a scene component as a battery."); }
        catch (ArgumentException) { }
        try
        {
            WriteContainer<UPowerSource?[], ScriptContainers.References<UPowerSource?, ScriptContainers.ComponentReference<UPowerSource>>>(
                nameof(ConnectedParts), [null, Battery]);
            throw new InvalidDataException("Accepted a battery as a scene component.");
        }
        catch (ArgumentException) { }
    }

    private void CheckCircuit(UBeaconSignal signal)
    {
        if (RemoteSupply is not UBeaconBattery remote || remote.Owner.Id == Id || remote == Battery ||
            remote.Owner.GetComponent<UBeaconBattery>() != remote || remote != signal.Supply || Battery.PoweredPart != signal ||
            ConnectedParts is not [UBeaconArm arm, null, UBeaconSignal linked] || arm != Arm || linked != signal ||
            ConnectedPartsLive[2] != signal || Panel is not { } panel || panel.Screen != signal ||
            panel.Circuit.Supply != Battery || panel.CircuitLive.Nodes[2] != Arm ||
            panel.ScreensLive[1] != signal || !panel.SourcesLive.Contains(remote) || !panel.SourcesLive.Contains(Battery))
            throw new InvalidDataException("A typed component reference did not resolve to the current script.");
    }

    // Called inside BeginPlay or OnReload, before AdvanceAsync yields. No component callback
    // order is assumed. Public GetScript lookups are tested after recovery has committed.
    private void CheckBindings(string phase)
    {
        if (Battery.Owner.Id != Id || Display.GetOwner()?.Id != Id || Arm.World != World ||
            !ReferenceEquals(GetComponent<UPowerSource>(), Battery) ||
            !ReferenceEquals(FindComponent<UBeaconPart>(Display.Id), Display) ||
            !ReferenceEquals(GetComponent<UBeaconArm>(), Arm))
            throw new InvalidOperationException($"Default components were not bound during {phase}.");
        if (phase == "BeginPlay" && !ReferenceEquals(Battery.GetScript<UBeaconBattery>(), Battery))
            throw new InvalidOperationException("The default battery script was unavailable at BeginPlay.");
        if (phase == "OnReload" && (FindComponent<UBeaconSignal>(State.Signal) == null ||
            !ReferenceEquals(GetComponentByClass(State.Power), Battery)))
            throw new InvalidOperationException("The dynamic scene component was unavailable during recovery.");
        if (phase == "OnReload") CheckCircuit(FindComponent<UBeaconSignal>(State.Signal)!);
    }

    private async Task VerifyComponentsAsync()
    {
        int previous = DistanceMoved switch
        {
            0 => 0, 10 => 1, 35 => 2,
            _ => throw new InvalidOperationException("Unexpected Beacon state.")
        };
        var offset = new FVector(3, 5, 7);
        UBeaconSignal signal;
        if (previous == 0)
        {
            signal = AddComponent<UBeaconSignal>();
            State = (signal.Id, TSubclassOf<UActorComponent>.Of<UPowerSource>());
            if (signal.Visit.Starts != 1 || !signal.AttachTo(Display) || !signal.AddComponentTag("Beacon.Signal"))
                throw new InvalidOperationException("The new scene component did not register and attach.");
            signal.SetRelativeLocation(offset);
            BindCircuit(signal);
        }
        else
        {
            signal = FindComponent<UBeaconSignal>(State.Signal) ??
                throw new InvalidOperationException("The dynamic signal was lost across reload.");
        }

        for (int i = 0; i < 24 && (Battery.Visit.Ticks == 0 || Arm.Visit.Ticks == 0 ||
            Display.Visit.Ticks == 0 || signal.Visit.Ticks == 0); ++i)
            await World.NextFrameAsync();
        if (Pivot.GetAttachParent() != GetRootComponent() || Arm.GetAttachParent() != Pivot ||
            !ReferenceEquals(Display.GetAttachParent()?.GetScript<UBeaconPart>(), Arm) ||
            !ReferenceEquals(Tip.GetAttachParent()?.GetScript<UBeaconDisplay>(), Display) ||
            signal.GetAttachParent()?.Id != Display.Id || signal.GetRelativeTransform().Translation != offset)
            throw new InvalidOperationException("The mixed native and managed scene hierarchy changed.");

        var parts = GetComponents<UBeaconPart>();
        var proxy = FindComponent<UActorComponent>(Battery.Id);
        if (parts.Length != 3 || !parts.Contains(Arm) || !parts.Contains(Display) || !parts.Contains(signal) ||
            !ReferenceEquals(proxy?.GetScript<UPowerSource>(), Battery) ||
            !ReferenceEquals(proxy?.GetScript<UBeaconBattery>(), Battery) || proxy?.GetScript<UBeaconPart>() != null ||
            !ReferenceEquals(GetComponent<UBeaconSignal>(), signal) ||
            !ReferenceEquals(FindComponentByTag<UBeaconDisplay>("Beacon.Signal"), signal) ||
            !ReferenceEquals(FindComponent<USceneComponent>(State.Signal)?.GetScript<UBeaconPart>(), signal))
            throw new InvalidOperationException("Component queries did not resolve the current derived scripts.");

        CheckCircuit(signal);
        UBeaconPart? selected = Arm;
        var panel = Panel!;
        if (panel.ExchangeSupply(Battery, ref selected, out var output, panel.Circuit, panel.Screens, panel.Sources,
                out var snapshot) != Battery || selected != signal || output != signal ||
            snapshot.Length != 4 || snapshot[0] != Arm || snapshot[1] != Display || snapshot[2] != null || snapshot[3] != Arm)
            throw new InvalidDataException("Typed component ref, out, return or container mismatch.");
        Arm.Advance(previous, 1);
        Display.Advance(previous, 2);
        signal.Advance(previous, 3);
        Battery.Visit.Check(nameof(Battery), previous, 17 + previous);
        if (Battery.Charge != 17 + previous || Battery.Gain != 3 + previous)
            throw new InvalidOperationException("Base or derived battery properties were lost.");
        int amount = 9;
        if (Battery.ReadPowerLabel("level", ref amount) != $"level/{17 + previous}/battery" ||
            amount != 9 + Battery.Charge + Battery.Gain + 100 * GameEntry.Revision)
            throw new InvalidOperationException("Inherited component events did not reach this DLL.");
        Battery.Gain++;
        Battery.ChargeChanged(++Battery.Charge);

        // Reuse the battery class to verify independent component registrations on the same actor.
        var spare = (UBeaconBattery)AddComponent(TSubclassOf<UActorComponent>.Of<UBeaconBattery>());
        var spareProxy = FindComponent<UActorComponent>(spare.Id);
        if (spare.Visit.Starts != 1 || spare.Charge != 17 || spare.Id == Battery.Id ||
            !ReferenceEquals(spareProxy?.GetScript<UPowerSource>(), spare) || GetComponents<UPowerSource>().Length != 2 ||
            GetComponentsByClass(State.Power).Length != 2)
            throw new InvalidOperationException("Dynamic battery registration touched the default instance.");
        var remote = RemoteSupply;
        RemoteSupply = null;
        if (RemoteSupply != null) throw new InvalidDataException("Failed to clear the component reference.");
        RemoteSupply = spare;
        if (RemoteSupply != spare) throw new InvalidDataException("Failed to assign the spare battery.");
        var secondSpare = AddComponent<UBeaconBattery>();
        panel.Sources = [remote, spare, secondSpare, null];
        spare.DestroyComponent();
        secondSpare.DestroyComponent();
        if (panel.Sources.Count != 2 || panel.SourcesLive.Count != 2 || !panel.SourcesLive.Contains(null) ||
            panel.SourcesLive.Add(null) || panel.SourcesLive.TryReplace(null, remote) ||
            !panel.SourcesLive.TryReplace(null, Battery) || panel.SourcesLive.Contains(null) ||
            !panel.Sources.SetEquals([remote, Battery]))
            throw new InvalidDataException("Expired components did not collapse to a single replaceable null.");
        var lastSpare = AddComponent<UBeaconBattery>();
        panel.SourcesLive.Add(lastSpare);
        lastSpare.DestroyComponent();
        if (!panel.SourcesLive.Contains(null) || !panel.SourcesLive.Remove(null) ||
            panel.SourcesLive.Remove(null) || panel.SourcesLive.Count != 2 || !panel.SourcesLive.Add(null))
            throw new InvalidDataException("Live set lookup or removal lost an expired component.");
        if (RemoteSupply != null) throw new InvalidDataException("A destroyed component still resolved.");
        RemoteSupply = remote;
        try { RemoteSupply = spare; throw new InvalidDataException("Accepted a retired component script."); }
        catch (ObjectDisposedException) { }
        CheckCircuit(signal);
        if (spare.Visit.Ends != 1 || !spare.LifetimeToken.IsCancellationRequested || spare.IsValid() ||
            spareProxy?.GetScript<UBeaconBattery>() != null || FindComponent<UPowerSource>(spare.Id) != null ||
            !ReferenceEquals(GetComponent<UPowerSource>(), Battery) || Battery.Charge != 18 + previous)
            throw new InvalidOperationException("DestroyComponent did not retire only the spare battery.");
    }
'@
$source = $source.Replace($start, "$start`n            CheckBindings(phase);")
$source = $source.Replace($frame, "$frame`n            await VerifyComponentsAsync();")
# Only insert the probe after editing the original template. It has its own NextFrameAsync loop.
$source = $source.Replace($declaration, "$declaration<(ComponentId Signal, TSubclassOf<UActorComponent> Power)>").Replace($property, "$probe`n`n$property")
if (-not $Editor) {
    $entry = "$game/Managed/GameEntry.cs"
    $gameEntry = [IO.File]::ReadAllText($entry)
    $anchor = 'internal const int Revision = 2;'
    if (!$gameEntry.Contains($anchor)) { throw "Missing V2 hook in $entry." }
    $afterRestore = @'
internal const int Revision = 2;
    internal static Action? AfterRestore;
    public void OnWorldReload(ActorWorld world) => AfterRestore?.Invoke();
'@
    [IO.File]::WriteAllText($entry, $gameEntry.Replace($anchor, $afterRestore))
    $reload = '_ = AdvanceAsync("OnReload");'
    $move = 'DistanceMoved += step;'
    if (!$source.Contains($reload) -or !$source.Contains($move)) { throw "Missing rollback hooks in $beacon." }
    $onReload = @'
#if GAME_PATCH
        if (File.Exists(Path.Combine(Path.GetDirectoryName(typeof(ActorWorld).Assembly.Location)!, "Rollback.ready")))
        {
            var script = FindComponent<UBeaconSignal>(State.Signal) ?? throw new InvalidDataException("Lost the dynamic signal.");
            var proxy = FindComponent<USceneComponent>(State.Signal) ?? throw new InvalidDataException("Lost the proxy.");
            void CheckLifetime()
            {
                foreach (var target in new USceneComponent[] { script, proxy })
                {
                    try { target.DestroyComponent(); throw new InvalidDataException("Destroyed a live component during recovery."); }
                    catch (InvalidOperationException) { }
                }
                try { AddComponent<UBeaconSignal>(); throw new InvalidDataException("Added a component during recovery."); }
                catch (InvalidOperationException) { }
            }
            CheckLifetime();
            CheckCircuit(script);
            try { RemoteSupply = null; throw new InvalidDataException("Changed a component reference during recovery."); }
            catch (InvalidOperationException) { }
            try { Battery.Charge = 0; throw new InvalidDataException("Changed a live property during recovery."); }
            catch (InvalidOperationException) { }
            GameEntry.AfterRestore = () =>
            {
                CheckLifetime();
                var position = GetActorLocation();
                try { SetActorLocation(position); throw new InvalidDataException("Allowed a world write during entry validation."); }
                catch (InvalidOperationException) { }
                try { Battery.Charge = 0; throw new InvalidDataException("Allowed a property write during entry validation."); }
                catch (InvalidOperationException) { }
                try { World.SpawnTargetPoint(position); throw new InvalidDataException("Allowed spawn during entry validation."); }
                catch (InvalidOperationException) { }
                throw new InvalidOperationException("Intentional component rollback.");
            };
            return;
        }
#endif
        _ = AdvanceAsync("OnReload");
'@
    $afterMove = @'
DistanceMoved += step;
#if !GAME_PATCH
            string marker = Path.Combine(Path.GetDirectoryName(typeof(ActorWorld).Assembly.Location)!, "Rollback");
            if (File.Exists(marker))
            {
                var signal = FindComponent<UBeaconSignal>(State.Signal) ?? throw new InvalidDataException("Missing original signal.");
                File.Move(marker, marker + ".ready");
                while (!File.Exists(marker + ".resume")) await World.NextFrameAsync();
                if (!ReferenceEquals(signal, FindComponent<UBeaconSignal>(State.Signal)) || signal.VisitStamp != 3 ||
                    signal.LifetimeToken.IsCancellationRequested || !ReferenceEquals(Battery, GetComponent<UPowerSource>()) ||
                    Battery.Charge != 18 || Battery.AmplifyReading(9) != 113)
                    throw new InvalidDataException("Rollback lost the V1 script, component state or event dispatch.");
                CheckCircuit(signal);
                signal.DestroyComponent();
                if (signal.Visit.Ends != 1 || FindComponent<UBeaconSignal>(State.Signal) != null ||
                    Battery.PoweredPart != null || Panel!.Screen != null || Panel.ScreensLive[1] != null || ConnectedPartsLive[2] != null)
                    throw new InvalidDataException("Could not retire the V1 signal after rollback.");
                File.Move(marker + ".resume", marker + ".passed");
                return;
            }
#endif
'@
    $source = $source.Replace($reload, $onReload).Replace($move, $afterMove)
}
[IO.File]::WriteAllText($beacon, $source)
if ($InitOnly) { return $game }

if (!$Editor) {
    & $cli build $game -Engine $Engine
    & $cli verify $game -Engine $Engine
    Write-Host "PASS Shipping managed components, scene attachments, events and dynamic lifetime V1 -> V2 -> V1. Report at $game/out/Verify.json"
    $bin = "$game/out/Package/Windows/$name/Binaries/Win64"
    $marker = "$bin/Managed/Rollback"
    function Wait-ComponentRollback([string] $stage) {
        $timer = [Diagnostics.Stopwatch]::StartNew()
        while (![IO.File]::Exists("$marker.$stage")) {
            if ($timer.Elapsed.TotalSeconds -ge 20) { throw "Rollback timed out at $stage. Inspect $bin/Beacon.csv." }
            Start-Sleep -Milliseconds 75
        }
    }
    try {
        [IO.File]::WriteAllText($marker, '')
        & $cli run $game -Engine $Engine
        try {
            Wait-ComponentRollback ready
            try {
                & $cli hotfix $game -Engine $Engine
                throw 'V2 unexpectedly committed.'
            } catch {
                if ($_.Exception.Message -cne 'error Intentional component rollback.') { throw }
            }
            [IO.File]::Move("$marker.ready", "$marker.resume")
            Wait-ComponentRollback passed
        } finally { & $cli stop $game -Engine $Engine }
    } finally {
        foreach ($suffix in '', '.ready', '.resume', '.passed') { [IO.File]::Delete("$marker$suffix") }
    }
    Write-Host 'PASS rejected V2 left the V1 components, properties, events and lifetime intact.'
    return
}

& $cli prepare $game -Engine $Engine
$test = 'UnrealNet.Editor.PlayReload'
$report = "$game/out/ManagedComponents"
$log = "$report.log"
$flags = @("$game/$name.uproject", '-unattended', '-nop4', '-nosound', '-NullRHI', '-NoSplash', '-NoAutoSave', '-NoLiveCoding',
    "-ExecCmds=Automation RunTests $test", '-TestExit=Automation Test Queue Empty', "-ReportExportPath=$report",
    '-stdout', '-FullStdOutLogOutput', '-UnrealNetManagedComponents')
& "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" @flags *> $log
if ($LASTEXITCODE -or ![IO.File]::Exists("$report/index.json")) { throw "PIE did not complete. Inspect $log." }
$results = Get-Content -LiteralPath "$report/index.json" -Raw | ConvertFrom-Json
$run = @($results.tests | Where-Object fullTestPath -EQ $test)
$trace = "$game/Binaries/UnrealNet/Win64/Beacon.csv"
if ($run.Count -ne 1 -or $run[0].state -ne 'Success' -or $run[0].errors -or $run[0].warnings) {
    throw "PIE failed. Inspect $trace and $log."
}
$calls = @($run[0].entries | ForEach-Object {
    if ($_.event.message -match '^Managed component ProcessEvent, typed Blueprint array and multicast V(\d+) visit (\d+)$') {
        "$($Matches[1])/$($Matches[2])"
    }
})
if (($calls -join ',') -cne '1/1,2/2,1/3,1/1') { throw "Missing component call coverage. Inspect $report/index.json." }
$rows = @(Get-Content -LiteralPath $trace | ConvertFrom-Csv -Header PID,Phase,Version,Actor,Class,Start,End,BeforeX,AfterX,Distance)
if ($rows.Count -ne 4 -or ($rows.Distance -join ',') -cne '10,35,45,10' -or ($rows.Version -join ',') -cne '1,2,1,1' -or
    ($rows.Phase -join ',') -cne 'BeginPlay,OnReload,OnReload,BeginPlay') {
    throw "Incomplete PIE reload and restart. Inspect $trace."
}
Write-Host "PASS PIE managed components, typed Blueprint array, multicast and dynamic lifetime V1 -> V2 -> V1 and a fresh world. Report at $report/index.json"
