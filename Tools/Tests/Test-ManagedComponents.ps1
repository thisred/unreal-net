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
    [UFunction(BlueprintNativeEvent = true)] public partial int AmplifyReading(int input);

    private int AmplifyReading_Implementation(int input) => input + Gain + 100 * GameEntry.Revision;

    protected override string ReadPowerLabel_Implementation(string prefix, ref int amount)
    {
        var label = base.ReadPowerLabel_Implementation(prefix, ref amount);
        amount = AmplifyReading(amount);
        return label + "/battery";
    }
}

[UClass]
public abstract partial class UBeaconPart : USceneComponent
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int VisitStamp { get; set; }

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
        if (phase == "OnReload" && FindComponent<UBeaconSignal>(State) == null)
            throw new InvalidOperationException("The dynamic scene component was unavailable during recovery.");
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
            State = signal.Id;
            if (signal.Visit.Starts != 1 || !signal.AttachTo(Display) || !signal.AddComponentTag("Beacon.Signal"))
                throw new InvalidOperationException("The new scene component did not register and attach.");
            signal.SetRelativeLocation(offset);
        }
        else
        {
            signal = FindComponent<UBeaconSignal>(State) ??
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
            !ReferenceEquals(FindComponent<USceneComponent>(State)?.GetScript<UBeaconPart>(), signal))
            throw new InvalidOperationException("Component queries did not resolve the current derived scripts.");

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
        var spare = AddComponent<UBeaconBattery>();
        var spareProxy = FindComponent<UActorComponent>(spare.Id);
        if (spare.Visit.Starts != 1 || spare.Charge != 17 || spare.Id == Battery.Id ||
            !ReferenceEquals(spareProxy?.GetScript<UPowerSource>(), spare) || GetComponents<UPowerSource>().Length != 2)
            throw new InvalidOperationException("Dynamic battery registration touched the default instance.");
        spare.DestroyComponent();
        if (spare.Visit.Ends != 1 || !spare.LifetimeToken.IsCancellationRequested || spare.IsValid() ||
            spareProxy?.GetScript<UBeaconBattery>() != null || FindComponent<UPowerSource>(spare.Id) != null ||
            !ReferenceEquals(GetComponent<UPowerSource>(), Battery) || Battery.Charge != 18 + previous)
            throw new InvalidOperationException("DestroyComponent did not retire only the spare battery.");
    }
'@
$source = $source.Replace($start, "$start`n            CheckBindings(phase);")
$source = $source.Replace($frame, "$frame`n            await VerifyComponentsAsync();")
# Only insert the probe after editing the original template. It has its own NextFrameAsync loop.
$source = $source.Replace($declaration, "$declaration<ComponentId>").Replace($property, "$probe`n`n$property")
[IO.File]::WriteAllText($beacon, $source)
if ($InitOnly) { return $game }

if (!$Editor) {
    & $cli build $game -Engine $Engine
    & $cli verify $game -Engine $Engine
    Write-Host "PASS Shipping managed components, scene attachments, events and dynamic lifetime V1 -> V2 -> V1. Report at $game/out/Verify.json"
    return
}

& $cli prepare $game -Engine $Engine
$test = 'UnrealNet.Editor.PlayReload'
$report = "$game/out/ManagedComponents"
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
if ($rows.Count -ne 4 -or ($rows.Distance -join ',') -cne '10,35,45,10' -or ($rows.Version -join ',') -cne '1,2,1,1' -or
    ($rows.Phase -join ',') -cne 'BeginPlay,OnReload,OnReload,BeginPlay') {
    throw "Incomplete PIE reload and restart. Inspect $trace."
}
Write-Host "PASS PIE managed components, scene attachments, events and dynamic lifetime V1 -> V2 -> V1 and a fresh world. Report at $report/index.json"
