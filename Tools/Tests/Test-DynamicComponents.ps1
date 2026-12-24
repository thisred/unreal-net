#requires -Version 7.2
[CmdletBinding()]
param(
    [Alias('Project')] [string] $Destination,
    [Alias('Sdk')] [string] $SdkRoot = "$PSScriptRoot/../..",
    [string] $Engine
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$sdk = (Get-Item -LiteralPath $SdkRoot).FullName
$cli = "$sdk/unreal-net.ps1"
if (!$Engine) { $Engine = & "$sdk/Tools/CLI/DefaultEngine.ps1" }
if (!$Destination) { $Destination = "$sdk/out/Dynamic-$([guid]::NewGuid().ToString('N').Substring(0,8))/DynamicLab" }
$game = [IO.Path]::TrimEndingDirectorySeparator($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination))
if (Test-Path -LiteralPath $game) { throw "Expected a new directory: $game" }
$name = [IO.Path]::GetFileName($game)
& $cli init $game -Engine $Engine
& $cli prepare $game -Engine $Engine
$plugin = "$game/Plugins/OrbitBridge"
$native = @("$plugin/Binaries/Win64/UnrealEditor-OrbitBridge.dll", "$plugin/Binaries/Win64/UnrealEditor-UnrealNetEditor.dll",
    "$plugin/Source/OrbitBridge/Public/OrbitScriptTypes.h")
$hashes = (Get-FileHash -LiteralPath $native).Hash

# No component was known to the native build. Publish both kinds via the editor, then add Capacity in place.
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace __GAME__;

[UClass]
public sealed partial class UDcBattery : UActorComponent
{
    [UProperty(17, BlueprintReadWrite = true)] public partial int Charge { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int LastReceipt { get; set; }
    // NEW_FIELD

    internal int Arrived;
    public override void BeginPlay() => Arrived = Charge;
    public override void OnReload() => Arrived = Charge;
    [UDelegate] public partial void ChargeChanged(int amount);
    [UFunction] public void ReceiveCharge(int amount) => LastReceipt = amount;

    [UFunction]
    public int AddCharge(int delta)
    {
        Charge += delta;
        ChargeChanged(Charge);
        return Charge + 100 * GameEntry.Revision;
    }
}

[UClass]
public sealed partial class UDcMount : USceneComponent
{
    [UProperty(9, BlueprintReadWrite = true)] public partial int OffsetUnits { get; set; }

    [UFunction(BlueprintNativeEvent = true)]
    public partial string DescribeMount(string prefix, ref int amount);

    private string DescribeMount_Implementation(string prefix, ref int amount)
    {
        amount += OffsetUnits;
        return $"{prefix}/{GameEntry.Revision}";
    }
}
'@
$source = $source.Replace('__GAME__', $name)
$file = "$game/Managed/DynamicComponents.cs"
[IO.File]::WriteAllText($file, $source)
[IO.File]::WriteAllText("$file.next", $source.Replace('// NEW_FIELD',
    '[UProperty(30, BlueprintReadWrite = true)] public partial int Capacity { get; set; }'))
$beacon = "$game/Managed/A${name}Beacon.cs"
$before = 'var before = GetActorLocation();'
$probe = @'
var battery = DistanceMoved == 0 ? AddComponent<UDcBattery>() : GetComponent<UDcBattery>();
            var mount = DistanceMoved == 0 ? AddComponent<UDcMount>() : GetComponent<UDcMount>();
            int expected = DistanceMoved switch { 0 => 17, 10 => 18, 35 => 19, _ => -1 };
            if (battery == null || mount == null || battery.Arrived != expected || battery.Charge != expected ||
                !ReferenceEquals(GetComponent<UDcBattery>(), battery) || !ReferenceEquals(GetComponent<UDcMount>(), mount))
                throw new InvalidDataException("Dynamic components lost their identity or charge.");
            var offset = new FVector(0, 0, mount.OffsetUnits);
            if (DistanceMoved == 0) mount.SetRelativeLocation(offset);
            int amount = 1;
            if (mount.GetAttachParent() != GetRootComponent() || mount.GetRelativeTransform().Translation != offset ||
                mount.DescribeMount("origin", ref amount) != $"origin/{GameEntry.Revision}" || amount != 10)
                throw new InvalidDataException("Dynamic scene attachment or Blueprint event failed.");
            var before = GetActorLocation();
'@
[IO.File]::WriteAllText($beacon, [IO.File]::ReadAllText($beacon).Replace($before, $probe))

function Invoke-ComponentTest([string]$Test, [string]$ReportName, [switch]$Reopen) {
    $report = "$game/out/$ReportName"
    $flags = @("$game/$name.uproject", '-unattended', '-nop4', '-nosound', '-NullRHI', '-NoSplash', '-NoAutoSave', '-NoLiveCoding',
        "-ExecCmds=Automation RunTests $Test", '-TestExit=Automation Test Queue Empty', "-ReportExportPath=$report",
        '-stdout', '-FullStdOutLogOutput', '-UnrealNetDynamicComponents')
    if ($Reopen) { $flags += '-UnrealNetReopenComponents' }
    & "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" @flags *> "$report.log"
    if ($LASTEXITCODE -or ![IO.File]::Exists("$report/index.json")) { throw "Editor did not complete. Inspect $report.log." }
    $results = Get-Content -LiteralPath "$report/index.json" -Raw | ConvertFrom-Json
    $run = @($results.tests | Where-Object fullTestPath -EQ $Test)
    if ($run.Count -ne 1 -or $run[0].state -ne 'Success' -or $run[0].errors -or $run[0].warnings) {
        throw "Component test failed. Inspect $report.log."
    }
    $run[0].entries.event.message
}

$messages = Invoke-ComponentTest 'UnrealNet.Editor.PlayReload' 'DynamicComponents'
$calls = @($messages | ForEach-Object {
    if ($_ -match '^Dynamic components V(\d+) visit (\d+)$') { "$($Matches[1])/$($Matches[2])" }
})
if (($calls -join ',') -cne '1/1,2/2,1/3,1/1') { throw 'Missing dynamic component ProcessEvent coverage.' }
$trace = "$game/Binaries/UnrealNet/Win64/Beacon.csv"
$rows = @(Get-Content -LiteralPath $trace | ConvertFrom-Csv -Header PID,Phase,Version,Actor,Class,Start,End,BeforeX,AfterX,Distance)
if ($rows.Count -ne 4 -or ($rows.Distance -join ',') -cne '10,35,45,10' -or ($rows.Version -join ',') -cne '1,2,1,1' -or
    ($rows.Phase -join ',') -cne 'BeginPlay,OnReload,OnReload,BeginPlay') {
    throw "Incomplete PIE reload and restart. Inspect $trace."
}
$saved = Invoke-ComponentTest 'UnrealNet.Editor.SavedComponents' 'SaveComponents'
$restored = Invoke-ComponentTest 'UnrealNet.Editor.SavedComponents' 'ReopenComponents' -Reopen
$menu = 'Verified component menu BP_DcBattery and BP_DcMount.'
if ($saved -cnotcontains $menu -or $restored -cnotcontains $menu) { throw 'Missing Add Component menu coverage.' }
if (Compare-Object $hashes (Get-FileHash -LiteralPath $native).Hash) { throw 'A native module or UHT header changed during dynamic registration.' }

# Both rejection paths must leave the last working pair of DLLs and the active reflection layout intact.
$managed = "$game/Binaries/UnrealNet/Win64/Managed"
$outputs = @("$managed/EditorTypes.json", "$managed/Orbit.Game.dll", "$managed/Patch/Orbit.Game.dll")
$active = (Get-FileHash -LiteralPath $outputs).Hash
$original = [IO.File]::ReadAllText($file)
try {
    [IO.File]::WriteAllText($file, $original.Replace('UProperty(17,', 'UProperty(17, ClampMin = 0,'))
    try {
        & $cli compile $game -Engine $Engine -Candidate ([guid]::NewGuid().ToString('N'))
        throw 'Dynamic compilation accepted a native-only metadata change.'
    } catch {
        if ($_.Exception.Message -notlike 'Static UE declarations changed*') { throw }
    }
    [IO.File]::WriteAllText($file, $original.Replace('UProperty(17,', 'UProperty(18,'))
    try {
        & $cli patch $game -Engine $Engine
        throw 'PIE patching accepted a change to the component layout.'
    } catch {
        if ($_.Exception.Message -notlike 'UE reflection types changed*') { throw }
    }
} finally {
    [IO.File]::WriteAllText($file, $original)
}
if (Compare-Object $active (Get-FileHash -LiteralPath $outputs).Hash) { throw 'An invalid change replaced active outputs.' }
Write-Host "PASS dynamic components, layout migration, PIE reload, saved Blueprints and cold restart. Reports at $game/out"
