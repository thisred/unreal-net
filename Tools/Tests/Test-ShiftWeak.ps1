#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(ParameterSetName = 'Test')] [switch] $Prepared
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject")) {
    throw 'Use a temporary PowerShiftManaged project under out/.'
}
$file = "$game/Managed/AShiftWeakProbe.cs"
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UClass]
public sealed partial class UShiftWeakRecord : UObject
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int Payload { get; set; }
}

[UClass, ActorDefaults(RootName = "WeakProbeRoot")]
public sealed partial class AShiftWeakProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int WeakStage { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial TWeakObjectPtr<AActor> WatchedActor { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial TWeakObjectPtr<AShiftWeakProbe> WatchedPeer { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial TWeakObjectPtr<UActorComponent> WatchedPart { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial TWeakObjectPtr<UObject> WatchedObject { get; set; }

    private TWeakObjectPtr<AActor> _cachedActor;
    private TWeakObjectPtr<AShiftWeakProbe> _cachedPeer;
    private TWeakObjectPtr<UActorComponent> _cachedPart;
    private TWeakObjectPtr<UObject> _cachedObject;

    public override void BeginPlay() => WeakStage = 1;

    [UFunction]
    public int WatchPeer(AShiftWeakProbe? subject)
    {
        if (subject == null || subject.Id == Id || subject.GetRootComponent() is not { } root ||
            !WatchedActor.IsNull || !WatchedPeer.IsNull || !WatchedPart.IsNull || !WatchedObject.IsNull)
            return -1;

        var entry = World.NewObject<UShiftWeakRecord>();
        entry.Payload = 73;
        WatchedActor = new(subject);
        WatchedPeer = new(subject);
        WatchedPart = new(root);
        WatchedObject = new(entry);

        _cachedActor = WatchedActor;
        _cachedPeer = WatchedPeer;
        _cachedPart = WatchedPart;
        _cachedObject = WatchedObject;
        if (!_cachedActor.IsValid() || _cachedActor.Get()?.Id != subject.Id ||
            !_cachedPeer.IsValid() || _cachedPeer.Get() != subject ||
            !_cachedPart.IsValid() || _cachedPart.Get()?.Owner.Id != subject.Id ||
            !_cachedObject.IsValid() || _cachedObject.Get() is not UShiftWeakRecord { Payload: 73 })
            return -2;
        return WeakStage = 2;
    }

    [UFunction]
    public int ClearExpired()
    {
        // Retained managed weak handles and new UPROPERTY reads must both reject collected objects.
        if (_cachedActor.IsValid() || _cachedActor.Get() != null || _cachedPeer.IsValid() || _cachedPeer.Get() != null ||
            _cachedPart.IsValid() || _cachedPart.Get() != null || _cachedObject.IsValid() || _cachedObject.Get() != null)
            return -3;
        if (WatchedActor.IsValid() || WatchedActor.Get() != null || WatchedPeer.IsValid() || WatchedPeer.Get() != null ||
            WatchedPart.IsValid() || WatchedPart.Get() != null || WatchedObject.IsValid() || WatchedObject.Get() != null)
            return -4;
        WatchedActor = default;
        WatchedPeer = default;
        WatchedPart = default;
        WatchedObject = default;
        if (!WatchedActor.IsNull || !WatchedPeer.IsNull || !WatchedPart.IsNull || !WatchedObject.IsNull)
            return -5;
        return WeakStage = 3;
    }
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
} elseif ($Prepared) {
    throw 'Run Test-ShiftWeak.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftWeak ShiftWeakProbe ShiftWeak -Prepared:$Prepared
$mode = if ($Prepared) { 'Native' } else { 'Dynamic' }
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe $mode
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode weak references before destruction and after UE garbage collection in PIE. Reports are in $reports."
