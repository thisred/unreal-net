#requires -Version 7.2
[CmdletBinding()]
param(
    [Alias('Project')] [string] $Destination,
    [Alias('Sdk')] [string] $SdkRoot = "$PSScriptRoot/../..",
    [string] $Engine,
    [switch] $WithNativeTarget,
    [switch] $WithShipping
)

# By default all five types first appear after prepare. Saving the hub must include its
# forward references, its self edge and the record's edge back to the hub.
$source = @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace __GAME__;

[UClass]
public sealed partial class ADrUnit : AActor
{
    [UProperty(BlueprintReadWrite = true)] public partial ADrUnit? Partner { get; set; }
    [UFunction(BlueprintNativeEvent = true)] public partial ADrUnit? ResolvePartner(ADrUnit? candidate);
    private ADrUnit? ResolvePartner_Implementation(ADrUnit? candidate) => candidate == Partner ? Partner : null;
}

[UClass] public sealed class UDrCell : UActorComponent { }
[UClass] public sealed class UDrMount : USceneComponent { }

[UClass]
public sealed partial class UDrHub : UObject
{
    [UProperty(17, BlueprintReadWrite = true)] public partial int Coins { get; set; }
    // NEW_FIELD
    [UProperty(0, BlueprintReadWrite = true)] public partial int Receipt { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UDrHub? Peer { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial ADrUnit? Unit { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UDrRecord? Contact { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UDrCell? Cell { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial UDrMount? Mount { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial ADrUnit?[] Units { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial Dictionary<int, UDrRecord?> Contacts { get; set; }
    [UProperty(BlueprintReadWrite = true)] public partial HashSet<UDrCell?> Cells { get; set; }

    [UDelegate] public partial void Linked(ADrUnit? target, UDrCell? source);
    [UFunction] public void ReceiveLink(ADrUnit? target, UDrCell? source) =>
        Receipt = target == Unit && source == Cell ? GameEntry.Revision : -1;

    // Entered via ProcessEvent on the same object across both DLL replacements.
    [UFunction]
    public ADrUnit? SelectUnit(ADrUnit? candidate, ref UDrRecord? selected, out UDrMount? socket)
    {
        socket = Mount;
        if (candidate == null || candidate != Unit || selected != null) return null;
        selected = Contact;
        Linked(candidate, Cell);
        return candidate;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial UDrCell? Route(ADrUnit?[] choices, ref UDrMount? selected, out UDrRecord? result);

    private UDrCell? Route_Implementation(ADrUnit?[] choices, ref UDrMount? selected, out UDrRecord? result)
    {
        result = Contact;
        if (choices is not [null, ADrUnit candidate] || candidate != Unit || selected != Mount) return null;
        selected = null;
        return Cell;
    }
}

[UClass]
public sealed partial class UDrRecord : UObject
{
    [UProperty(BlueprintReadWrite = true)] public partial UDrHub? Hub { get; set; }
}
'@

$probe = @'
int expected = DistanceMoved switch { 0 => 17, 10 => 18, 35 => 19, _ => -1 };
            if (DistanceMoved == 0)
            {
                var state = World.NewObject<UDrHub>();
                RetainedState = state;
                state.Peer = state;
                state.Unit = World.SpawnActor<ADrUnit>(new FVector(0, 500, 0)).GetScript<ADrUnit>();
                state.Unit!.Partner = state.Unit;
                var contact = World.NewObject<UDrRecord>();
                contact.Hub = state;
                state.Contact = contact;
                state.Cell = AddComponent<UDrCell>();
                state.Mount = AddComponent<UDrMount>();
                state.Units = [null, state.Unit];
                state.Contacts = new() { [0] = null, [1] = contact };
                state.Cells = [null, state.Cell];
            }
            if (RetainedState is not UDrHub hub || hub.Coins != expected || hub.Peer != hub ||
                hub.Contact?.Hub != hub || hub.Unit == null || hub.Mount == null || hub.Cell == null ||
                hub.Unit.ResolvePartner(hub.Unit) != hub.Unit ||
                hub.Mount != GetComponent<UDrMount>() || hub.Cell != GetComponent<UDrCell>() ||
                hub.Units is not [null, ADrUnit unit] || unit != hub.Unit ||
                hub.Contacts[0] != null || hub.Contacts[1] != hub.Contact || !hub.Cells.SetEquals([null, hub.Cell]))
                throw new InvalidDataException("Lost a typed property, cyclic link or container element.");
            var selected = hub.Mount;
            if (hub.Route(hub.Units, ref selected, out var record) != hub.Cell || selected != null || record != hub.Contact)
                throw new InvalidDataException("Typed BlueprintNativeEvent did not round-trip its arguments.");
            hub.Coins++;
            var before = GetActorLocation();
'@

$shipping = if ($WithShipping) {
    # Exercise the cooked class as well as the separate graph created by the native factories.
    $cooked = @'
const string path = "/Game/UnrealNet/Generated/CS_DrUnit.CS_DrUnit_C";
            if (DistanceMoved == 0)
            {
                ActiveUnit = World.SpawnActor(World.LoadActorClass(path), new FVector(0, 750, 0));
                var script = ActiveUnit.GetScript<ADrUnit>()!;
                script.Partner = script;
            }
            if (ActiveUnit?.GetClassPath() != path || ActiveUnit.GetScript<ADrUnit>() is not ADrUnit cooked ||
                cooked.Partner != cooked || cooked.ResolvePartner(cooked) != cooked)
                throw new InvalidDataException("Lost the cooked Actor reference or event.");
            var before = GetActorLocation();
'@
    $probe.Replace('var before = GetActorLocation();', $cooked)
}
$baseline = if ($WithNativeTarget) {
    $source.Substring(0, $source.IndexOf('[UClass] public sealed class UDrCell'))
}
& "$PSScriptRoot/Run-DynamicTests.ps1" -Destination $Destination -SdkRoot $SdkRoot -Engine $Engine `
    -Kind References -Source $source -Probe $probe -Baseline $baseline -ShippingProbe $shipping
