#requires -Version 7.2
[CmdletBinding(DefaultParameterSetName = 'Test')]
param(
    [Parameter(Mandatory)] [string] $Project,
    [string] $Engine,
    [Parameter(Mandatory, ParameterSetName = 'Seed')] [switch] $SeedOnly,
    [Parameter(Mandatory, ParameterSetName = 'Clean')] [switch] $Clean,
    [Parameter(Mandatory, ParameterSetName = 'Test')] [switch] $Prepared
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$game = (Get-Item -LiteralPath $Project).FullName
if ($game -notmatch '[/\\]out[/\\]' -or ![IO.File]::Exists("$game/PowerShiftManaged.uproject")) {
    throw 'Use a temporary PowerShiftManaged project under out/.'
}
$file = "$game/Managed/AShiftInterfacesProbe.cs"
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

[UInterface]
public interface IShiftPower
{
    [UFunction] int Charge(int units);
}

[UClass]
public sealed partial class AShiftRelay : AActor, IShiftPower
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int StoredCharge { get; set; }
    [UFunction]
    public TScriptInterface<IShiftPower> Exchange(TScriptInterface<IShiftPower> incoming,
        ref TScriptInterface<IShiftPower> current, out TScriptInterface<IShiftPower> previous)
    {
        previous = current;
        current = incoming;
        return previous;
    }

    public override void BeginPlay() => StoredCharge = 10;
    [UFunction] public int Charge(int units) => StoredCharge += units;
}

[UClass]
public sealed partial class AShiftBooster : AActor, IShiftPower
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int StoredCharge { get; set; }
    public override void BeginPlay() => StoredCharge = 20;
    [UFunction] public int Charge(int units) => StoredCharge += 3 * units;
}

[BlueprintProxy("/Script/OrbitBridge.ShiftRelay")]
public sealed partial class ShiftInterfaceView : BlueprintProxy
{
    [BlueprintMember]
    public partial TScriptInterface<IShiftPower> Exchange(TScriptInterface<IShiftPower> incoming,
        ref TScriptInterface<IShiftPower> current, out TScriptInterface<IShiftPower> previous);
}

[BlueprintProxy("/Script/OrbitBridge.ShiftInterfacesProbe")]
public sealed partial class ShiftSelfView : BlueprintProxy
{
    [BlueprintMember] public partial TScriptInterface<IShiftPower> MirrorPower(TScriptInterface<IShiftPower> input);
}

[UClass]
public sealed partial class AShiftInterfacesProbe : AActor
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int InterfacesStage { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial TScriptInterface<IShiftPower> Target { get; set; }

    public override void BeginPlay() => InterfacesStage = Target.IsNull && Target.Get() == null ? 1 : -1;

    [UFunction]
    public TScriptInterface<IShiftPower> MirrorPower(TScriptInterface<IShiftPower> input) => input;

    private AShiftRelay? _relay;

    [UFunction]
    public int RouteCharge(AActor? source, int amount)
    {
        if (source == null)
        {
            Target = default;
            return Target.IsNull && Target.Get() == null ? 0 : -1;
        }
        IShiftPower? power = source.GetScript<AShiftRelay>();
        power ??= source.GetScript<AShiftBooster>();
        if (power == null) return -2;
        // A second UE receiver exercises actual cross-actor dispatch without re-entering this script.
        _relay ??= power as AShiftRelay;
        if (_relay == null) return -5;
        var view = new ShiftInterfaceView(_relay);
        TScriptInterface<IShiftPower> next = new(power);
        var result = view.Exchange(default, ref next, out var before);
        if (result.Get() != power || before.Get() != power || !next.IsNull) return -3;
        result = view.Exchange(new(power), ref next, out before);
        if (!result.IsNull || !before.IsNull || next.Get() != power) return -4;
        var self = new ShiftSelfView(this);
        if (self.MirrorPower(next).Get() != power || !self.MirrorPower(default).IsNull) return -6;
        Target = next;
        return ApplyCharge(amount);
    }

    [UFunction]
    public int ApplyCharge(int amount) => Target.Get()?.Charge(amount) ?? -1;
}
'@
if ([IO.File]::Exists($file)) {
    if ([IO.File]::ReadAllText($file) -cne $source) { throw "Refusing to replace $file." }
    if ($Clean) { Remove-Item -LiteralPath $file; return }
} elseif ($Clean) {
    return
} elseif ($Prepared) {
    throw 'Run Test-ShiftInterfaces.ps1 -SeedOnly before prepare.'
} else {
    [IO.File]::WriteAllText($file, $source)
}
if ($SeedOnly) { return }

. "$PSScriptRoot/Run-PowerShiftProbe.ps1" ShiftInterfaces ShiftInterfacesProbe ShiftInterfaces -Prepared:$Prepared
$mode = 'Native'
$original = "$game/Content/PowerShift"
$inputs = @($file, "$original/Calibration.umap", "$original/Blueprints/BP_Calibration.uasset",
    "$original/Blueprints/BP_Lift.uasset", "$original/Blueprints/BP_Rules.uasset")
$before = (Get-FileHash -LiteralPath $inputs).Hash
Invoke-PowerShiftProbe $mode
if (Compare-Object $before (Get-FileHash -LiteralPath $inputs).Hash) { throw 'An original asset or the probe changed.' }
Write-Host "Verified $mode UInterface dispatch and TScriptInterface properties in PIE. Reports are in $reports."
