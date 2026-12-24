#requires -Version 7.2
[CmdletBinding()]
param(
    [Alias('Project')] [string] $Destination,
    [Alias('Sdk')] [string] $SdkRoot = "$PSScriptRoot/../..",
    [string] $Engine
)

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

& "$PSScriptRoot/Run-DynamicTests.ps1" @PSBoundParameters -Kind Components -Source $source -Probe $probe
