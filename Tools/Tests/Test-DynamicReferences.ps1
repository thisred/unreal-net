#requires -Version 7.2
[CmdletBinding()]
param(
    [Alias('Project')] [string] $Destination,
    [Alias('Sdk')] [string] $SdkRoot = "$PSScriptRoot/../..",
    [string] $Engine,
    [switch] $WithNativeTarget,
    [switch] $WithShipping
)

# Saving the hub must include its targets, the record's back edge, and the
# observer hierarchy which points to the hub but is never referenced by it.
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

[UStruct]
public struct FDrMember
{
    // NEW_STRUCT_FIELD
    [UProperty] public UDrHub? Holder { get; set; }
    [UProperty] public ADrUnit? Unit { get; set; }
    [UProperty] public UDrRecord? Contact { get; set; }
    [UProperty] public UDrCell? Cell { get; set; }
    [UProperty] public UDrMount? Mount { get; set; }
}

[UStruct]
public struct FDrRoster
{
    [UProperty] public FDrMember Current { get; set; }
    [UProperty] public FDrMember[] Members { get; set; }
    [UProperty] public ADrUnit?[] Units { get; set; }
    [UProperty] public Dictionary<int, UDrRecord?> Contacts { get; set; }
    [UProperty] public HashSet<UDrCell?> Cells { get; set; }
}

[UStruct]
public struct FDrWatch
{
    [UProperty] public UDrHub?[] Targets { get; set; }
}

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
    [UProperty(BlueprintReadWrite = true)] public partial FDrRoster Roster { get; set; }

    [UFunction(BlueprintNativeEvent = true)]
    public partial FDrMember InspectRoster(FDrRoster snapshot);

    private FDrMember InspectRoster_Implementation(FDrRoster snapshot) =>
        snapshot.Current.Unit == Unit && snapshot.Current.Contact == Contact &&
        snapshot.Current.Mount == Mount && snapshot.Current.Cell == Cell &&
        snapshot.Units is [null, ADrUnit actor] && actor == Unit &&
        snapshot.Contacts[0] == null && snapshot.Contacts[1] == Contact &&
        snapshot.Cells.SetEquals([null, Cell]) ? snapshot.Members[1] : default;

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

[UClass]
public abstract partial class UDrObserver : UObject
{
    // This hierarchy is linked to the hub only by a collection inside a struct.
    [UProperty(BlueprintReadWrite = true)] public partial FDrWatch Watch { get; set; }
}

[UClass] public sealed class UDrMonitor : UDrObserver { }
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
                var member = new FDrMember
                    { Holder = state, Unit = state.Unit, Contact = contact, Cell = state.Cell, Mount = state.Mount };
                state.Roster = new FDrRoster
                {
                    Current = member, Members = [default, member], Units = [null, null],
                    Contacts = state.Contacts, Cells = state.Cells
                };
                if (!state.RosterLive.Units.TrySet(1, state.Unit))
                    throw new InvalidDataException("Could not update a live struct reference.");
            }
            if (RetainedState is not UDrHub hub || hub.Coins != expected || hub.Peer != hub ||
                hub.Contact?.Hub != hub || hub.Unit == null || hub.Mount == null || hub.Cell == null ||
                hub.Mount != GetComponent<UDrMount>() || hub.Cell != GetComponent<UDrCell>() ||
                hub.Units is not [null, ADrUnit unit] || unit != hub.Unit ||
                hub.Contacts[0] != null || hub.Contacts[1] != hub.Contact || !hub.Cells.SetEquals([null, hub.Cell]))
                throw new InvalidDataException("Lost a typed property, cyclic link or container element.");
            var monitor = World.NewObject<UDrMonitor>();
            monitor.Watch = new FDrWatch { Targets = [null, hub] };
            if (monitor.Watch.Targets is not [null, UDrHub observed] || observed != hub)
                throw new InvalidDataException("Lost a typed reference in an inherited struct.");
            var roster = hub.Roster;
            var inspected = hub.InspectRoster(roster);
            if (roster.Members is not [{ Unit: null, Cell: null, Contact: null, Mount: null }, _] ||
                inspected.Holder != hub || inspected.Unit != unit || inspected.Mount != hub.Mount ||
                inspected.Contact != hub.Contact || inspected.Cell != hub.Cell)
                throw new InvalidDataException("Nested struct references did not survive the property and event round-trip.");
            var selected = hub.Mount;
            if (hub.Route(hub.Units, ref selected, out var record) != hub.Cell || selected != null || record != hub.Contact)
                throw new InvalidDataException("Typed BlueprintNativeEvent did not round-trip its arguments.");
            hub.Coins++;
            __CHECK_PARTNER__
            var before = GetActorLocation();
'@

$shipping = if ($WithShipping) {
    # The generated hub's typed fields and Route pins also require both component factories
    # to return instances of the matching cooked classes. Neither has a user Blueprint child.
    $cooked = @'
const string path = "/Game/UnrealNet/Generated/CS_DrUnit.CS_DrUnit_C";
            const string childPath = "/Game/UnrealNet/BP_DrUnit.BP_DrUnit_C";
            if (unit.GetClassPath() != path ||
                monitor.GetClassPath() != "/Game/UnrealNet/Generated/CS_DrMonitor.CS_DrMonitor_C" ||
                hub.GetClassPath() != "/Game/UnrealNet/Generated/CS_DrHub.CS_DrHub_C" ||
                hub.Contact?.GetClassPath() != "/Game/UnrealNet/Generated/CS_DrRecord.CS_DrRecord_C")
                throw new InvalidDataException("A generic factory did not select the generated Blueprint parent.");
            if (DistanceMoved == 0)
            {
                var child = World.SpawnActor(World.LoadActorClass(childPath), new FVector(0, 1000, 0)).GetScript<ADrUnit>()!;
                child.Partner = unit;
                unit.Partner = child;
                if (child.GetClassPath() != childPath || child.ResolvePartner(unit) != unit || unit.ResolvePartner(child) != child)
                    throw new InvalidDataException("An explicit user Blueprint lost its class or inherited typed event.");
                ActiveUnit = World.SpawnActor(World.LoadActorClass(path), new FVector(0, 750, 0));
                var script = ActiveUnit.GetScript<ADrUnit>()!;
                script.Partner = unit;
                unit.Partner = script;
            }
            if (ActiveUnit?.GetClassPath() != path || ActiveUnit.GetScript<ADrUnit>() is not ADrUnit cooked ||
                cooked == unit || cooked.Partner != unit || unit.Partner != cooked ||
                cooked.ResolvePartner(unit) != unit || unit.ResolvePartner(cooked) != cooked)
                throw new InvalidDataException("Generic and explicit Actor creation did not share a typed reference graph.");
'@
    $probe.Replace('__CHECK_PARTNER__', $cooked)
}
$probe = $probe.Replace('__CHECK_PARTNER__', 'if (unit.ResolvePartner(unit) != unit) throw new InvalidDataException("Lost the Actor self reference.");')
$baseline = if ($WithNativeTarget) {
    $source.Substring(0, $source.IndexOf('[UClass] public sealed class UDrCell'))
}
& "$PSScriptRoot/Run-DynamicTests.ps1" -Destination $Destination -SdkRoot $SdkRoot -Engine $Engine `
    -Kind References -Source $source -Probe $probe -Baseline $baseline -ShippingProbe $shipping
