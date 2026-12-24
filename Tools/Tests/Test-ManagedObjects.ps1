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
if (!$Destination) { $Destination = "$sdk/out/Objects-$([guid]::NewGuid().ToString('N').Substring(0,8))/ObjectLab" }
$game = [IO.Path]::TrimEndingDirectorySeparator($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination))
if (Test-Path -LiteralPath $game) { throw "Expected a new directory: $game" }
$name = [IO.Path]::GetFileName($game)
& $cli init $game -Engine $Engine

# The actor holds the native object through a UE property. Each DLL must materialize
# its own UFriendState proxy, even when V1 is loaded again after V2.
@'
using Orbit.Bindings;
using Orbit.Contracts;
using System.Collections.Generic;

namespace __GAME__;

[UEnum]
public enum EFriendRank : byte
{
    Unknown = 0,
    Regular = 7,
    Favorite = 42
}

[UStruct]
public struct FFriendGroup
{
    [UProperty] public UFriendState? Leader { get; set; }
    [UProperty] public UFriendState?[] Members { get; set; }
    [UProperty] public ABeaconBase? Captain { get; set; }
    [UProperty] public ABeaconUnit?[] Observers { get; set; }
    [UProperty] public EFriendRank Rank { get; set; }
}

[UClass]
public sealed partial class UFriendProfile : UObject
{
    [UProperty(BlueprintReadWrite = true)]
    public partial URelationship? Contact { get; set; }

    // Forward reference to UFriendState. The callback goes through a generated UE function.
    [UFunction(BlueprintNativeEvent = true)]
    public partial UFriendState? SelectContact(UFriendState? candidate, ref UFriendState? current, out UFriendProfile? owner);

    private UFriendState? SelectContact_Implementation(UFriendState? candidate, ref UFriendState? current, out UFriendProfile? owner)
    {
        var previous = current;
        current = candidate;
        owner = candidate == null ? null : this;
        return previous;
    }

    // Simulate a mismatched caller bypassing the public C# setter.
    internal void CheckWrongType()
    {
        try { WriteObjectReference(nameof(Contact), this); }
        catch (ArgumentException) { return; }
        throw new InvalidOperationException("UE accepted the wrong object class.");
    }
}

[UClass]
public abstract partial class URelationship : UObject
{
    [UProperty(17, BlueprintReadWrite = true)]
    public partial int Reputation { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial string FriendLabel { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial URelationship?[] Links { get; set; }

    [UFunction]
    public abstract int FriendScore(int bonus);
}

[UClass]
public partial class UFriendState : URelationship
{
    [UProperty(0.25f, BlueprintReadWrite = true)]
    public partial float Affinity { get; set; }

    [UProperty(true, BlueprintReadWrite = true)]
    public partial bool Online { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial int[] FriendIds { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial FVector MeetingPoint { get; set; }

    [UProperty(VisibleInstanceOnly = true)]
    public partial AActor? Requester { get; set; }

    [UProperty(VisibleInstanceOnly = true)]
    public partial ABeaconBase? TypedRequester { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial ABeaconBase?[] Watchers { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial Dictionary<int, ABeaconUnit?> Units { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial HashSet<ABeaconBase?> Audience { get; set; }

    [UProperty(VisibleInstanceOnly = true)]
    public partial UObject? RelatedState { get; set; }

    [UProperty(VisibleInstanceOnly = true)]
    public partial UFriendProfile? Profile { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial UFriendProfile?[] Profiles { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial Dictionary<string, UFriendState?> Contacts { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial HashSet<UFriendState?> Party { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial EFriendRank Rank { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial FFriendGroup Squad { get; set; }

    [UProperty(VisibleInstanceOnly = true)]
    public partial FFriendGroup[] Groups { get; set; }

    [UProperty(0, VisibleInstanceOnly = true)]
    public partial int LastSignal { get; set; }

    // Deliberately managed only. The new proxy must start clean after each reload.
    internal int ProxyVisit { get; set; }

    public override int FriendScore(int bonus) => 1000 * GameEntry.Revision + Reputation + bonus;

    [UFunction(BlueprintNativeEvent = true)]
    public partial int AdjustBonus(int bonus);

    protected virtual int AdjustBonus_Implementation(int bonus) => FriendScore(bonus);

    [UFunction(BlueprintNativeEvent = true)]
    public partial string ResolveFriend(string prefix, ref int total, out UFriendState? peer);

    protected virtual string ResolveFriend_Implementation(string prefix, ref int total, out UFriendState? peer)
    {
        // Re-enter UE while the outer call frame still has pending ref/out parameters.
        total = AdjustBonus(total);
        peer = this;
        return $"{prefix}/{ProxyVisit}";
    }

    [UFunction(BlueprintImplementableEvent = true)]
    public partial void ShowFriend(int score);

    [UDelegate]
    public partial void FriendScored(int score, UFriendState? source, ABeaconBase? witness);

    [UFunction]
    public void ReceiveScore(int score, UFriendState? source, ABeaconBase? witness) =>
        LastSignal = ReferenceEquals(source, this) && witness is ABeaconUnit && ReferenceEquals(witness, TypedRequester)
            ? score : -1;

    [UFunction]
    public virtual string DescribeFriend(string prefix, ref int total, out UFriendState? peer)
    {
        string summary = ResolveFriend(prefix, ref total, out peer);
        ShowFriend(total);
        FriendScored(total, peer, TypedRequester);
        return summary;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial UFriendState?[] GatherFriends(Dictionary<string, UFriendState?> known, ref UFriendProfile?[] pending,
        out HashSet<UFriendState?> found, FFriendGroup group);

    private UFriendState?[] GatherFriends_Implementation(Dictionary<string, UFriendState?> known, ref UFriendProfile?[] pending,
        out HashSet<UFriendState?> found, FFriendGroup group)
    {
        if (pending.Length != 2 || pending[1] != Profile || group.Leader != this ||
            group.Rank != Rank || group.Members.Length != 2)
            throw new InvalidOperationException("Typed container inputs did not reach the native event.");
        pending = [pending[1], null];
        found = [known["Main"], known["Empty"]];
        return [group.Members[0], group.Members[1], known["Main"]];
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial ABeaconBase? ExchangeBeacon(ABeaconBase? next, ref ABeaconUnit? current, out ABeaconBase?[] snapshot,
        Dictionary<int, ABeaconUnit?> candidates, HashSet<ABeaconBase?> expected);

    private ABeaconBase? ExchangeBeacon_Implementation(ABeaconBase? next, ref ABeaconUnit? current,
        out ABeaconBase?[] snapshot, Dictionary<int, ABeaconUnit?> candidates, HashSet<ABeaconBase?> expected)
    {
        if (candidates[5] != TypedRequester || candidates[0] != null || !expected.SetEquals(Audience))
            throw new InvalidOperationException("Lost Actor types in a native event container.");
        var previous = current;
        current = (ABeaconUnit?)next;
        snapshot = [previous, next];
        return previous;
    }

    internal void BindRequester(ABeaconUnit actor)
    {
        if (TypedRequester != null || Watchers.Length != 0 || Units.Count != 0 || Audience.Count != 0)
            throw new InvalidOperationException("Non-empty Actor defaults.");
        TypedRequester = actor;
        TypedRequester = null;
        if (TypedRequester != null) throw new InvalidOperationException("Failed to clear a typed Actor property.");
        TypedRequester = actor;
        Watchers = [null];
        WatchersLive.Add(actor);
        Units = new() { [0] = null };
        UnitsLive.Set(5, actor);
        Audience = [null];
        if (!AudienceLive.Add(actor) || AudienceLive.Add(actor))
            throw new InvalidOperationException("Lost Actor identity in a live set.");

        // Bypass the generated setter to check that UE also enforces the property class.
        var wrong = World.SpawnTargetPoint(new FVector(0, 0, 500));
        try
        {
            try { WriteActorReference(nameof(TypedRequester), wrong); throw new InvalidOperationException("Accepted a target point."); }
            catch (ArgumentException) { }
            try
            {
                WriteContainer<AActor?[], ScriptContainers.References<AActor?, ScriptContainers.ActorReference>>(
                    nameof(Watchers), [actor, wrong]);
                throw new InvalidOperationException("Accepted an unrelated actor in the array.");
            }
            catch (ArgumentException) { }
            if (TypedRequester != actor || Watchers is not [null, var retained] || retained != actor)
                throw new InvalidOperationException("A rejected write changed the original Actor references.");
        }
        finally { wrong.Destroy(); }
    }

    internal void VerifyCalls(int visit)
    {
        ABeaconUnit? active = null;
        var requester = TypedRequester ?? throw new InvalidOperationException("Lost the active Actor script.");
        if (ExchangeBeacon(requester, ref active, out var first, Units, Audience) != null || active != requester ||
            first.Length != 2 || first[0] != null || first[1] != requester ||
            ExchangeBeacon(null, ref active, out var second, Units, Audience) != requester || active != null ||
            second.Length != 2 || second[0] != requester || second[1] != null)
            throw new InvalidOperationException("Typed Actor input, result or ref/out did not round-trip.");

        // Run in Shipping too. Both native events must dispatch back into the active DLL.
        int previous = LastSignal;
        int total = 13;
        string summary = DescribeFriend("好友", ref total, out var peer);
        if (total != 1000 * GameEntry.Revision + 100 + visit + 13 + 25 + 5 || !ReferenceEquals(peer, this) ||
            summary != $"VIP/好友/{visit}/ok" || LastSignal != (previous == 0 ? 0 : total))
            throw new InvalidOperationException("UObject event dispatch, proxy identity or ref/out transfer failed.");
        if (this is not UPriorityFriend vip || vip.MeasurePriority(2) != 27 || vip.FormatPriority("P") != "P25")
            throw new InvalidOperationException("A derived native event used an inherited slot.");

        var profile = Profile!;
        UFriendState? selected = null;
        if (profile.SelectContact(this, ref selected, out var owner) != null || selected != this || owner != profile ||
            profile.SelectContact(null, ref selected, out owner) != this || selected != null || owner != null)
            throw new InvalidOperationException("Object input, result, ref or out lost its type or identity.");
        var pending = Profiles;
        var results = GatherFriends(Contacts, ref pending, out var found, Squad);
        if (results.Length != 3 || results[0] != this || results[1] != null || results[2] != this ||
            pending.Length != 2 || pending[0] != profile || pending[1] != null || !found.SetEquals(Party))
            throw new InvalidOperationException("Typed object array, map, struct or set round trip failed.");
    }

    internal void VerifyDefaults()
    {
        if (Reputation != 17 || Affinity != 0.25f || !Online || FriendLabel != string.Empty ||
            FriendIds.Length != 0 || MeetingPoint != default || Requester != null || RelatedState != null || Profile != null ||
            Rank != EFriendRank.Unknown || Squad.Leader != null || Squad.Members.Length != 0 || Groups.Length != 0)
            throw new InvalidOperationException("Unexpected UFriendState defaults.");
        var profile = World.NewObject<UFriendProfile>();
        profile.Contact = this;
        profile.Contact = null;
        if (profile.Contact != null) throw new InvalidOperationException("Typed reference did not clear.");
        profile.Contact = this;
        profile.CheckWrongType();
        Profile = profile;
        Links = [null, this, World.NewObject<UFriendState>()];
        if (Links[2]!.FriendScore(0) != 1000 * GameEntry.Revision + 17)
            throw new InvalidOperationException("A concrete parent used its child's override.");
        Profiles = [null];
        ProfilesLive.Add(profile);
        Contacts = new() { ["Empty"] = null };
        ContactsLive.Set("Main", this);
        Party = [null];
        if (!PartyLive.Add(this) || PartyLive.Add(this))
            throw new InvalidOperationException("Typed live set lost UE object identity.");

        // A deliberately mismatched codec must not replace even the first element.
        try
        {
            WriteContainer<UObject?[], ScriptContainers.References<UObject?, ScriptContainers.ObjectReference>>(
                nameof(Profiles), [profile, this]);
        }
        catch (ArgumentException) { return; }
        throw new InvalidOperationException("A typed container accepted the wrong UE class.");
    }

    internal void RecordVisit(ABeaconUnit actor, int visit)
    {
        ProxyVisit = visit;
        Reputation = 100 + visit;
        Affinity = -0.5f * visit;
        Online = visit % 2 == 0;
        FriendLabel = $"好友 {visit} {GetPathName()}";
        FriendIds = [visit, -17, 42];
        MeetingPoint = new FVector(visit, -2.5, 3.75);
        Requester = actor;
        RelatedState = this;
        ((UPriorityFriend)this).Memo = $"visit-{visit}";
        Rank = visit == 2 ? EFriendRank.Regular : EFriendRank.Favorite;
        Squad = new FFriendGroup { Leader = this, Rank = Rank, Members = [this], Captain = actor, Observers = [null] };
        Groups = [];
        GroupsLive.Add(Squad);
        SquadLive.Members.Add(null);
        GroupsLive.At(0).Members.Add(this);
        GroupsLive.At(0).Observers.Add(actor);
    }

    internal void VerifyVisit(ABeaconUnit actor, int visit)
    {
        if (!ReferenceEquals(TypedRequester, actor) || ReferenceEquals(Requester, actor) ||
            WatchersLive.Count != 2 || WatchersLive[0] != null || WatchersLive[1] != actor ||
            UnitsLive.Count != 2 || UnitsLive[5] != actor || Units[0] != null ||
            AudienceLive.Count != 2 || !AudienceLive.Contains(actor) || !AudienceLive.Contains(null) ||
            Squad.Captain != actor || GroupsLive.At(0).Observers[1] != actor || Groups[0].Observers[1] != actor)
            throw new InvalidOperationException("Typed Actor fields did not resolve to the current script during reload or rollback.");
        if (Reputation != 100 + visit || Affinity != -0.5f * visit || Online != (visit % 2 == 0) ||
            FriendLabel != $"好友 {visit} {GetPathName()}" || !FriendIds.SequenceEqual(new[] { visit, -17, 42 }) ||
            MeetingPoint != new FVector(visit, -2.5, 3.75) || Requester?.Id != actor.Id ||
            !ReferenceEquals(RelatedState, this) || !ReferenceEquals(Profile?.Contact, this))
            throw new InvalidOperationException($"UFriendState lost native state from visit {visit}.");
        if (this is not UPriorityFriend { Priority: 25 } vip || vip.Memo != $"visit-{visit}" ||
            LinksLive.Count != 3 || LinksLive[0] != null || LinksLive[1] != this || Links[1] != this ||
            LinksLive[2]?.GetType() != typeof(UFriendState) || LinksLive[2]?.Reputation != 17)
            throw new InvalidOperationException("Lost inherited state, concrete runtime class or polymorphic identity.");
        if (ProfilesLive.Count != 2 || ProfilesLive[0] != null || ProfilesLive[1] != Profile ||
            ContactsLive.Count != 2 || ContactsLive["main"] != this || ContactsLive["Empty"] != null ||
            PartyLive.Count != 2 || !PartyLive.Contains(this) || !PartyLive.Contains(null))
            throw new InvalidOperationException("Lost live object collection after reload, rollback or GC.");
        var group = Squad;
        var groups = Groups;
        if (Rank != (visit == 2 ? EFriendRank.Regular : EFriendRank.Favorite) || group.Rank != Rank ||
            group.Leader != this || group.Members.Length != 2 || group.Members[0] != this || group.Members[1] != null ||
            groups.Length != 1 || groups[0].Leader != this || groups[0].Rank != Rank ||
            groups[0].Members.Length != 2 || groups[0].Members[1] != this || GroupsLive.At(0).Members[1] != this)
            throw new InvalidOperationException("Lost UObject enum, struct or nested typed array contents.");
    }
}

[UClass]
public sealed partial class UPriorityFriend : UFriendState
{
    [UProperty(25, BlueprintReadWrite = true)]
    public partial int Priority { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial string Memo { get; set; }

    public override int FriendScore(int bonus) => base.FriendScore(bonus) + Priority;
    protected override int AdjustBonus_Implementation(int bonus) => base.AdjustBonus_Implementation(bonus) + 5;

    protected override string ResolveFriend_Implementation(string prefix, ref int total, out UFriendState? peer)
        => base.ResolveFriend_Implementation(prefix, ref total, out peer) + "/ok";

    public override string DescribeFriend(string prefix, ref int total, out UFriendState? peer)
        => "VIP/" + base.DescribeFriend(prefix, ref total, out peer);

    [UFunction(BlueprintNativeEvent = true)]
    public partial int MeasurePriority(int value);
    private int MeasurePriority_Implementation(int value) => value + Priority;

    [UFunction(BlueprintNativeEvent = true)]
    public partial string FormatPriority(string prefix);
    private string FormatPriority_Implementation(string prefix) => prefix + Priority;
}
'@.Replace('__GAME__', $name) | Set-Content -LiteralPath "$game/Managed/UFriendState.cs" -Encoding utf8NoBOM

# The same native Beacon keeps both the parent UProperty and its component hierarchy.
# The separate AActor<int> state must also cross each managed instance replacement.
@'
using Orbit.Bindings;
using Orbit.Contracts;

namespace __GAME__;

[UClass]
public abstract partial class ABeaconBase : AActor<int>
{
    [UProperty(VisibleInstanceOnly = true)]
    public partial ABeaconUnit? Partner { get; set; }

    [UProperty(29, BlueprintReadWrite = true)]
    public partial int VisitStamp { get; set; }

    [DefaultComponent]
    public USceneComponent BeaconAnchor { get; private set; } = null!;

    [UFunction]
    public abstract int ReadBeacon(int bonus);

    [UFunction(BlueprintNativeEvent = true)]
    public partial string FormatBeacon(string prefix, ref int amount);

    protected virtual string FormatBeacon_Implementation(string prefix, ref int amount)
    {
        amount += VisitStamp;
        return prefix + State;
    }

    protected void VerifyBaseState(int previous)
    {
        if (State != previous || VisitStamp != 29 + previous)
            throw new InvalidOperationException($"Beacon expected visit {previous}, got state={State}, stamp={VisitStamp}.");
    }
}

[UClass]
public class ABeaconUnit : ABeaconBase
{
    public override int ReadBeacon(int bonus) => VisitStamp + bonus;
}
'@.Replace('__GAME__', $name) | Set-Content -LiteralPath "$game/Managed/ABeaconBase.cs" -Encoding utf8NoBOM

# Run before the template moves the actor and emits its success row to Beacon.csv.
$beacon = "$game/Managed/A${name}Beacon.cs"
$source = [IO.File]::ReadAllText($beacon)
$declaration = "public sealed partial class A${name}Beacon : AActor"
$property = '    [UProperty('
$hook = 'await World.NextFrameAsync();'
foreach ($anchor in $declaration, $property, $hook) {
    if ($source.Split($anchor, [StringSplitOptions]::None).Length -ne 2) { throw "Expected one '$anchor' in $beacon." }
}
$source = $source.Replace($declaration, "public sealed partial class A${name}Beacon : ABeaconUnit")
$probe = @'
    [DefaultComponent(Parent = nameof(BeaconAnchor))]
    public USceneComponent BeaconMarker { get; private set; } = null!;

    public override int ReadBeacon(int bonus) => base.ReadBeacon(bonus) + 100 * GameEntry.Revision;

    [UFunction(BlueprintNativeEvent = true)]
    public partial int AdjustBeacon(int amount);

    private int AdjustBeacon_Implementation(int amount) => amount + 100 * GameEntry.Revision;

    protected override string FormatBeacon_Implementation(string prefix, ref int amount)
    {
        string result = base.FormatBeacon_Implementation(prefix, ref amount);
        amount = AdjustBeacon(amount);
        return result + "/child";
    }

    private void VerifyBeacon(int previous)
    {
        VerifyBaseState(previous);
        var actor = World.FindActor(Id);
        if (actor is null || actor.GetScript<ABeaconBase>() is not { } parent || !ReferenceEquals(parent, this) ||
            !ReferenceEquals(actor.GetScript<A__GAME__Beacon>(), this))
            throw new InvalidOperationException("Beacon script lookup lost the current derived instance.");
        if (parent.BeaconAnchor.GetAttachParent() != GetRootComponent() ||
            BeaconMarker.GetAttachParent() != parent.BeaconAnchor || BeaconMarker.GetOwner()?.Id != Id)
            throw new InvalidOperationException("Beacon component hierarchy did not cross the class boundary.");
        var offset = new FVector(3, 5, 7);
        if (previous == 0) BeaconMarker.SetRelativeLocation(offset);
        if (BeaconMarker.GetRelativeTransform().Translation != offset)
            throw new InvalidOperationException("Beacon component transform was lost on reload.");
        int amount = 11;
        if (parent.FormatBeacon("visit/", ref amount) != $"visit/{previous}/child" ||
            amount != 11 + 29 + previous + 100 * GameEntry.Revision)
            throw new InvalidOperationException("Inherited Beacon event did not dispatch to the current DLL.");
    }

    [UProperty(VisibleInstanceOnly = true)]
    public partial UFriendState? RetainedState { get; set; }

    private void CheckRecovery()
    {
        if (!ReferenceEquals(Partner, this)) throw new InvalidOperationException("Wrong Actor script during recovery.");
        ExpectBlocked(() => Partner = null);
        int previous = DistanceMoved == 10 ? 1 : 2;
        VerifyBaseState(previous);
        ExpectBlocked(() => VisitStamp = 0);
        ExpectBlocked(() => AdjustBeacon(0));
        var state = RetainedState ?? throw new InvalidOperationException("Missing recovery proxy.");
        state.VerifyVisit(this, previous);
        ExpectBlocked(() => state.TypedRequester = null);
        ExpectBlocked(() => state.WatchersLive.Add(null));
        ExpectBlocked(() => state.Reputation = 0);
        ExpectBlocked(() => state.FriendLabel = "rejected");
        ExpectBlocked(() => state.AdjustBonus(5));
        ExpectBlocked(() => state.FriendScored(5, state, this));
        ExpectBlocked(() => state.ProfilesLive.Add(null));
        ExpectBlocked(() => state.Contacts = []);
        ExpectBlocked(() => state.GroupsLive.At(0).Members.Add(null));
        ExpectBlocked(() => state.Rank = EFriendRank.Unknown);
        ExpectBlocked(() => World.NewObject<UFriendState>());

        static void ExpectBlocked(Action operation)
        {
            try { operation(); }
            catch (InvalidOperationException) { return; }
            throw new InvalidOperationException("Mutation during recovery.");
        }
    }

    private void VerifyFriendState()
    {
        int visit = DistanceMoved switch
        {
            0 => 1, 10 => 2, 35 => 3,
            _ => throw new InvalidOperationException("Unexpected Beacon state.")
        };
        VerifyBeacon(visit - 1);
        State = visit;
        VisitStamp++;
        UFriendState state;
        if (visit == 1)
        {
            if (RetainedState != null) throw new InvalidOperationException("New world reused an old friend.");
            try
            {
                World.SpawnActor<ABeaconBase>(default);
                throw new InvalidOperationException("Spawned an abstract actor.");
            }
            catch (ArgumentException) { }
            try
            {
                World.NewObject<URelationship>();
                throw new InvalidOperationException("Created a managed instance of an abstract base.");
            }
            catch (ArgumentException) { }
            state = World.NewObject<UPriorityFriend>();
            state.VerifyDefaults();
            state.BindRequester(this);
            Partner = this;
            RetainedState = state;
        }
        else
        {
            state = RetainedState ??
                throw new InvalidOperationException("Missing UFriendState proxy from the current DLL.");
            state.VerifyVisit(this, visit - 1);
        }

        if (Partner != this || !state.IsValid() || state.GetClassPath() != "/Script/OrbitBridge.PriorityFriend" ||
            string.IsNullOrEmpty(state.GetPathName()) || state.ProxyVisit != 0)
            throw new InvalidOperationException("Invalid UFriendState class, path or stale managed proxy.");
        state.RecordVisit(this, visit);
        if (RetainedState is not UFriendState again || !ReferenceEquals(state, again) || again.ProxyVisit != visit)
            throw new InvalidOperationException("UFriendState proxy was not reused in this DLL.");
        again.VerifyVisit(this, visit);
        again.VerifyCalls(visit);
    }
'@.Replace('__GAME__', $name)
$check = 'VerifyFriendState();'
if ($Editor) {
    # Reuse the Actor fixture's actual K2 graph. The override calls its C# parent and
    # adds five. The Blueprint event calls RecordReward on the same instance.
    @'
using Orbit.Bindings;
using Orbit.Contracts;

namespace __GAME__;

[UClass]
public abstract partial class URewardPolicy : UObject
{
    [UProperty(0, BlueprintReadWrite = true)]
    public partial int LastReward { get; set; }

    [UFunction(BlueprintNativeEvent = true)]
    public partial int AdjustReward(int points);

    protected abstract int AdjustReward_Implementation(int points);

    [UFunction(BlueprintImplementableEvent = true)]
    public partial void OnReward(int amount);

    [UFunction]
    public abstract UFriendRules? PickRule(UFriendRules?[] choices);
}

[UClass]
public sealed partial class UFriendRules : URewardPolicy
{
    // The child Blueprint passes this array to PickRule. Both the generated parent and
    // its Blueprint subclass must round-trip through pins of the same concrete type.
    [UFunction]
    public UFriendRules? RequestRule(UFriendRules? alternative) => ChooseRule([null, this, alternative]);

    [UFunction(BlueprintImplementableEvent = true)]
    public partial UFriendRules? ChooseRule(UFriendRules?[] choices);

    public override UFriendRules? PickRule(UFriendRules?[] choices)
    {
        if (choices.Length != 3 || choices[0] != null || choices[1] != this ||
            choices[2] == null || choices[2] == this)
            throw new InvalidOperationException("Blueprint changed the typed rule array or proxy identity.");
        return choices[GameEntry.Revision];
    }

    [UFunction]
    public ABeaconBase? RequestBeacon(ABeaconBase? candidate) => ChooseBeacon([null, candidate]);

    [UFunction(BlueprintImplementableEvent = true)]
    public partial ABeaconBase? ChooseBeacon(ABeaconBase?[] choices);

    [UFunction]
    public ABeaconBase? PickBeacon(ABeaconBase?[] choices)
    {
        if (choices is not [null, ABeaconUnit unit] || !ReferenceEquals(unit.Partner, unit) ||
            unit.ReadBeacon(7) != unit.VisitStamp + 7 + 100 * GameEntry.Revision)
            throw new InvalidOperationException("Blueprint lost the derived Actor or resolved the wrong DLL.");
        return unit;
    }

    [UFunction]
    public void Acknowledge() => LastReward = 0;

    protected override int AdjustReward_Implementation(int points) => points * GameEntry.Revision;

    [UFunction]
    public void RecordReward(int amount) => LastReward = amount + 100 * GameEntry.Revision;

    [UFunction]
    public int Grant()
    {
        int reward = AdjustReward(7);
        OnReward(reward);
        return reward;
    }
}
'@.Replace('__GAME__', $name) | Set-Content -LiteralPath "$game/Managed/UFriendRules.cs" -Encoding utf8NoBOM

    # The automation command collects after RetainedState becomes non-null. Create more
    # temporary instances than a single sweep can visit, then stop allocating UObjects.
    $probe += @'

    [UProperty(VisibleInstanceOnly = true)]
    public partial UFriendRules? BaseRules { get; set; }

    [UProperty(VisibleInstanceOnly = true)]
    public partial UFriendRules? ChildRules { get; set; }

    private async Task CheckCollectionAsync()
    {
        if (DistanceMoved != 0) return;
        var retained = RetainedState!;
        var temporary = CreateTemporary();
        for (int i = 0; i < 120; i++)
        {
            await World.NextFrameAsync();
            if (StillLive(temporary)) continue;
            GC.Collect();
            if (temporary.IsAlive) continue;
            if (!retained.IsValid() || !ReferenceEquals(retained, RetainedState) || retained.ProxyVisit != 1)
                throw new InvalidOperationException("Native GC lost a retained friend.");
            retained.VerifyVisit(this, 1);
            return;
        }
        throw new InvalidOperationException("An unowned UObject or its proxy survived forced collection.");
    }

    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    private WeakReference CreateTemporary()
    {
        for (int i = 0; i < 70; i++) World.NewObject<UFriendState>();
        return new WeakReference(World.NewObject<UFriendState>());
    }

    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    private static bool StillLive(WeakReference reference) => reference.Target is UFriendState state && state.IsValid();
'@
    $check += "`n            await CheckCollectionAsync();"
}
$source = $source.Replace($hook, "$hook`n            $check").Replace($property, "$probe`n`n$property")
$reload = '_ = AdvanceAsync("OnReload");'
$move = 'DistanceMoved += step;'
if (!$source.Contains($reload) -or !$source.Contains($move)) { throw "Missing rollback hooks in $beacon." }
$onReload = @'
CheckRecovery();
#if GAME_PATCH
        if (File.Exists(Path.Combine(Path.GetDirectoryName(typeof(ActorWorld).Assembly.Location)!, "Rollback.ready")))
            throw new InvalidOperationException("Intentional UFriendState rollback.");
#endif
        _ = AdvanceAsync("OnReload");
'@
$afterMove = @'
DistanceMoved += step;
#if !GAME_PATCH
            string marker = Path.Combine(Path.GetDirectoryName(typeof(ActorWorld).Assembly.Location)!, "Rollback");
            if (File.Exists(marker))
            {
                var original = RetainedState!;
                File.Move(marker, marker + ".ready");
                while (!File.Exists(marker + ".resume")) await World.NextFrameAsync();
                if (!original.IsValid() || !ReferenceEquals(original, RetainedState) || original.ProxyVisit != 1 || DistanceMoved != 10)
                    throw new InvalidOperationException("Rollback lost the original V1 proxy or actor state.");
                VerifyBeacon(1);
                original.VerifyVisit(this, 1);
                original.RecordVisit(this, 2);
                original.VerifyVisit(this, 2);
                original.VerifyCalls(2);
                var temporary = World.SpawnActor<ABeaconUnit>(new FVector(0, 0, 500));
                var retired = temporary.GetScript<ABeaconUnit>() ??
                    throw new InvalidOperationException("A new actor did not bind after rollback.");
                original.TypedRequester = retired;
                if (!ReferenceEquals(original.TypedRequester, retired))
                    throw new InvalidOperationException("The restored registry resolved the wrong actor.");
                temporary.Destroy();
                if (original.TypedRequester != null)
                    throw new InvalidOperationException("A destroyed actor still resolved through its typed property.");
                original.TypedRequester = this;
                try
                {
                    original.TypedRequester = retired;
                    throw new InvalidOperationException("A retired Actor script was accepted.");
                }
                catch (ObjectDisposedException) { }
                original.VerifyVisit(this, 2);
                File.Move(marker + ".resume", marker + ".passed");
                return;
            }
#endif
'@
[IO.File]::WriteAllText($beacon, $source.Replace($reload, $onReload).Replace($move, $afterMove))
if ($InitOnly) { return $game }

if (!$Editor) {
    & $cli build $game -Engine $Engine
    & $cli verify $game -Engine $Engine
    Write-Host "PASS Shipping Actor and UObject inheritance, default components, polymorphic containers and nested events V1 -> V2 -> V1. Report at $game/out/Verify.json"
    $bin = "$game/out/Package/Windows/$name/Binaries/Win64"
    $marker = "$bin/Managed/Rollback"
    function Wait-ObjectRollback([string] $stage) {
        $timer = [Diagnostics.Stopwatch]::StartNew()
        while (![IO.File]::Exists("$marker.$stage")) {
            if ($timer.Elapsed.TotalSeconds -ge 20) { throw "Rollback timed out at $stage. Inspect $bin/Beacon.csv." }
            Start-Sleep -Milliseconds 75
        }
    }
    # Resume V1 only after the SDK acknowledges the intentional rejection.
    try {
        [IO.File]::WriteAllText($marker, '')
        & $cli run $game -Engine $Engine
        try {
            Wait-ObjectRollback ready
            try {
                & $cli hotfix $game -Engine $Engine
                throw 'V2 unexpectedly committed.'
            } catch {
                if ($_.Exception.Message -cne 'error Intentional UFriendState rollback.') { throw }
            }
            [IO.File]::Move("$marker.ready", "$marker.resume")
            Wait-ObjectRollback passed
        } finally { & $cli stop $game -Engine $Engine }
    } finally {
        foreach ($suffix in '', '.ready', '.resume', '.passed') { [IO.File]::Delete("$marker$suffix") }
    }
    Write-Host 'PASS rejected V2 restored V1 and its typed Actor references, destruction cleared the reference and retired writes were rejected.'
    return
}

& $cli prepare $game -Engine $Engine
$test = 'UnrealNet.Editor.PlayReload'
$report = "$game/out/ManagedObjects"
$log = "$report.log"
$flags = @("$game/$name.uproject", '-unattended', '-nop4', '-nosound', '-NullRHI', '-NoSplash', '-NoAutoSave', '-NoLiveCoding',
    "-ExecCmds=Automation RunTests $test", '-TestExit=Automation Test Queue Empty', "-ReportExportPath=$report",
    '-stdout', '-FullStdOutLogOutput', '-UnrealNetObjectGC', '-UnrealNetObjectCalls')
& "$Engine/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" @flags *> $log
if ($LASTEXITCODE -or ![IO.File]::Exists("$report/index.json")) { throw "PIE did not complete. Inspect $log." }
$results = Get-Content -LiteralPath "$report/index.json" -Raw | ConvertFrom-Json
$run = @($results.tests | Where-Object fullTestPath -EQ $test)
$trace = "$game/Binaries/UnrealNet/Win64/Beacon.csv"
if ($run.Count -ne 1 -or $run[0].state -ne 'Success' -or $run[0].errors -or $run[0].warnings) {
    throw "PIE failed. Inspect $trace and $log."
}
$calls = @($run[0].entries | ForEach-Object {
    if ($_.event.message -match '^UObject ProcessEvent, typed Actor and UObject Blueprint arrays and multicast V(\d+) visit (\d+)$') {
        "$($Matches[1])/$($Matches[2])"
    }
})
if (($calls -join ',') -cne '1/1,2/2,1/3,1/1') { throw "Missing UObject call coverage. Inspect $report/index.json." }
$rows = @(Get-Content -LiteralPath $trace | ConvertFrom-Csv -Header PID,Phase,Version,Actor,Class,Start,End,BeforeX,AfterX,Distance)
if ($rows.Count -ne 4 -or ($rows.Distance -join ',') -cne '10,35,45,10' -or ($rows.Version -join ',') -cne '1,2,1,1') {
    throw "Incomplete PIE reload and restart. Inspect $trace."
}
Write-Host "PASS PIE Actor and UObject inheritance, typed Actor and UObject Blueprint arrays and multicast V1 -> V2 -> V1 and a fresh world. Report at $report/index.json"
