#requires -Version 7.2
[CmdletBinding()]
param(
    [Alias('Project')] [string] $Destination,
    [Alias('Sdk')] [string] $SdkRoot = "$PSScriptRoot/../..",
    [string] $Engine,
    [switch] $WithNativeBase,
    [switch] $WithShipping
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

# The Actor has a concrete intermediate class. Several child names sort before their bases.
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace __GAME__;

[UClass]
public partial class AHiUnit : AHiRoot
{
    [UProperty(3, BlueprintReadWrite = true)] public partial int Factor { get; set; }
}
'@
$family = @'

[UClass]
public abstract partial class __BASE__ : __ROOT__
{
    [UProperty(17, BlueprintReadWrite = true)] public partial int Points { get; set; }
    // NEW_FIELD
    [UFunction] public virtual int Score(int delta) => Points + delta + 100 * GameEntry.Revision;
    [UFunction(BlueprintNativeEvent = true)] public partial string DescribePoints(string prefix, ref int value);

    protected virtual string DescribePoints_Implementation(string prefix, ref int value)
    {
        value += Points;
        return $"{prefix}/{GameEntry.Revision}";
    }
    __EVENT__
}

[UClass]
public sealed partial class __LEAF__ : __PARENT__
{
    [UProperty(5, BlueprintReadWrite = true)] public partial int Bonus { get; set; }
    [UFunction] public int ReadBonus() => Bonus;
    public override int Score(int delta) => base.Score(delta) + Bonus;

    protected override string DescribePoints_Implementation(string prefix, ref int value)
    {
        value += Bonus;
        return base.DescribePoints_Implementation(prefix, ref value) + "/leaf";
    }
    __HANDLER__
}
'@
foreach ($row in 'AActor AHiRoot AHiUnit AHiPawnItem', 'UObject UHiBase UHiBase UHiWallet',
    'UActorComponent UHiPower UHiPower UHiBattery', 'USceneComponent UHiNode UHiNode UHiMount') {
    $root, $base, $parent, $leaf = $row.Split(' ')
    $eventCode = $handler = ''
    if ($root -eq 'UObject') {
        $eventCode = @'
[UDelegate] public partial void PointsChanged(int amount);
    [UFunction] public int Notify(int delta) { PointsChanged(Points + delta); return Points + delta; }
'@
        $handler = @'
[UProperty(0, BlueprintReadWrite = true)] public partial int Receipt { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial int[] History { get; set; }
    [UFunction] public void ReceivePoints(int amount) => Receipt = amount;
'@
    }
    $source += $family.Replace('__ROOT__', $root).Replace('__BASE__', $base).Replace('__PARENT__', $parent).
        Replace('__LEAF__', $leaf).Replace('__EVENT__', $eventCode).Replace('__HANDLER__', $handler)
}

$probe = @'
int expected = DistanceMoved switch { 0 => 17, 10 => 18, 35 => 19, _ => -1 };
            if (DistanceMoved == 0)
            {
                ActiveUnit = __SPAWN__;
                RetainedState = World.NewObject<UHiWallet>();
                AddComponent<UHiBattery>();
                AddComponent<UHiMount>();
            }
            if (__CLASS_CHECK__ActiveUnit?.GetScript<AHiRoot>() is not AHiPawnItem actor ||
                !ReferenceEquals(actor, ActiveUnit.GetScript<AHiUnit>()) || actor.Factor != 3 ||
                RetainedState is not UHiWallet wallet ||
                GetComponent<UHiPower>() is not UHiBattery battery ||
                GetComponent<UHiNode>() is not UHiMount mount || mount.GetAttachParent() != GetRootComponent())
                throw new InvalidDataException("Dynamic base lookup lost a derived class.");
            __CHECKS__
            var before = GetActorLocation();
'@
$check = @'
{
                int value = 0;
                if (__ITEM__.Points != expected || __ITEM__.ReadBonus() != 5 ||
                    __ITEM__.DescribePoints("score", ref value) != $"score/{GameEntry.Revision}/leaf" ||
                    value != expected + 5) throw new InvalidDataException("Invalid inherited __ITEM__ event or property.");
                __ITEM__.Points++;
            }
'@
$checks = foreach ($item in 'actor','wallet','battery','mount') { $check.Replace('__ITEM__', $item) }
$probe = $probe.Replace('__CHECKS__', $checks -join "`n            ")
$shipping = if ($WithShipping) {
    # Load the cooked user Blueprint so that a fallback to the native factory cannot satisfy this test.
    $path = '/Game/UnrealNet/BP_HiPawnItem.BP_HiPawnItem_C'
    $probe.Replace('__SPAWN__', "World.SpawnActor(World.LoadActorClass(`"$path`"), new FVector(0, 500, 0))").
        Replace('__CLASS_CHECK__', "ActiveUnit?.GetClassPath() != `"$path`" || ")
}
$probe = $probe.Replace('__SPAWN__', 'World.SpawnActor<AHiPawnItem>(new FVector(0, 500, 0))').Replace('__CLASS_CHECK__', '')
$baseline = if ($WithNativeBase) {
    # Prepare with AHiRoot and AHiUnit, then add their leaf and the three other families.
    $source.Substring(0, $source.LastIndexOf('[UClass]', $source.IndexOf('class AHiPawnItem')))
}
& "$PSScriptRoot/Run-DynamicTests.ps1" -Destination $Destination -SdkRoot $SdkRoot -Engine $Engine `
    -Kind Hierarchy -Source $source -Probe $probe -Baseline $baseline -ShippingProbe $shipping
