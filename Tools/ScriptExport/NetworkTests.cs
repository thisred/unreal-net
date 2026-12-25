#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyNetworking()
    {
        Type[] family = [typeof(ANetScore), typeof(ANetTeam), typeof(ARefTarget), typeof(UNetObserver)];
        Type[] controller = [typeof(ANetController)];
        VerifyDynamicReferences([.. family, .. controller, typeof(ANetValues)]);
        // A reserved K2 pin still requires native registration for its entire inheritance
        // tree and its strong dependencies. A consumer can stay dynamic.
        VerifyReferenceGroups([.. family, typeof(ANetReservedRpc)], typeof(ANetScore), typeof(ANetTeam),
            typeof(ANetReservedRpc), typeof(ARefTarget));
        VerifyEditorNetworking([.. family, .. controller, typeof(ANetValues)]);
        string header = Program.Generate([.. family, .. controller], report: false);
        string[] expected =
        [
            "#include \"Net/UnrealNetwork.h\"",
            "SetScriptType(TEXT(\"Orbit.ScriptExport.ANetScore\"));\n        bReplicates = true;",
            "EditAnywhere, BlueprintReadOnly, ReplicatedUsing = OnRep_Score,",
            "EditAnywhere, BlueprintReadWrite, Replicated,",
            "bool bHasBadge = false;",
            "virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override",
            "Super::GetLifetimeReplicatedProps(OutLifetimeProps);\n        DOREPLIFETIME(ANetScore, Score);",
            "DOREPLIFETIME(ANetTeam, bHasBadge);",
            "DOREPLIFETIME(ANetTeam, Leader);",
            "void OnRep_Score()\n    {\n        NotifyScriptReplication(0);",
            "UFUNCTION(BlueprintCallable, Server, Reliable,",
            "void Submit(int32 Points);\n    virtual void Submit_Implementation(int32 Points)\n    {\n        CallScriptFunction(1, Points);",
            "case 1: Out = 0; Submit(Argument); return 0;",
            "ANetController : public AOrbitManagedPlayerController",
            "SetScriptType(TEXT(\"Orbit.ScriptExport.ANetController\"));\n        bReplicates = true;",
            "UFUNCTION(BlueprintCallable, Client, Unreliable,",
            "UFUNCTION(BlueprintCallable, NetMulticast, Reliable,",
            "virtual void Announce_Implementation(const FString& Message, int32 Amount)",
            "this->Announce(orbitArg0, orbitArg1);"
        ];
        foreach (string text in expected)
            if (!header.Contains(text)) throw new InvalidDataException($"Missing network export: {text}");
        if (header.Contains("DOREPLIFETIME(ANetTeam, Score)") ||
            Program.Generate(controller, report: false).Contains("GetLifetimeReplicatedProps"))
            throw new InvalidDataException("Register each lifetime property once, in its declaring class.");

        var score = new ScriptSurface(typeof(ANetScore));
        const string shape = "orbit-actor-v2/Orbit.ScriptExport.ANetScore|live:int32:Score=0|replicated:ro:OnRep_Score" +
            "|Callable:Void:OnRep_Score()|Server:reliable:Void:Submit(Points)";
        if (score.Schema != BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape))) ||
            score.LiveSlots[nameof(ANetScore.Score)] != 0 || score.EventSlots[nameof(ANetScore.Submit)] != 1 ||
            ScriptSurface.NativeImplementation(score.Functions[1]).Name != "Submit_Implementation" ||
            !new ScriptSurface(typeof(ANetController)).Functions.All(f => ScriptSurface.IsNativeEvent(ScriptSurface.KindOf(f))))
            throw new InvalidDataException("RPC routing, notification and reliability must agree with the managed contract.");

        Reject("Choose Replicated", typeof(ANetDuplicate));
        Reject("generated public partial", typeof(ANetSnapshot));
        Reject("Unsupported replicated property", typeof(ANetMap));
        Reject("Actor property", typeof(UNetSave));
        Reject("Actor property", typeof(FNetData));
        Reject("ReplicatedUsing requires", typeof(ANetUnknownNotify));
        Reject("exact property type", typeof(ANetBadNotify));
        Reject("exactly one of Server", typeof(ANetMixed));
        Reject("exactly one of Server", typeof(ANetReliableOnly));
        Reject("exactly one of Server", typeof(ANetEvent));
        Reject("public partial void RPC", typeof(ANetReturn));
        Reject("Unsupported RPC parameter", typeof(ANetOut));
        Reject("Missing or invalid", typeof(ANetMissing));
        Reject("RPC requires a [UClass] Actor", typeof(UNetRpc));
        Console.WriteLine("PASS  dynamic and native replication, RepNotify, RPC kinds, reliability, slots and native fallback.");
        VerifySubobjectReplication();
    }

    private static void VerifySubobjectReplication()
    {
        Type[] native = [typeof(ANetConditional), typeof(ANetPrevious), typeof(ANetPartOwner), typeof(UNetPart),
            typeof(UNetPartChild), typeof(UNetScene), typeof(UNetObject), typeof(UNetObjectChild), typeof(ANetObjectOwner)];
        VerifyReferenceGroups([.. native, typeof(ANetScore)], native[1..]);
        string header = Program.Generate(native, report: false);
        string[] expected =
        [
            "DOREPLIFETIME_CONDITION(ANetConditional, Points, COND_OwnerOnly);",
            "DOREPLIFETIME_CONDITION(UNetPart, bReady, COND_InitialOnly);",
            "DOREPLIFETIME_CONDITION(UNetObject, Score, COND_SkipOwner);",
            "ScriptType = TEXT(\"Orbit.ScriptExport.UNetPart\");\n        SetIsReplicatedByDefault(true);",
            "ScriptType = TEXT(\"Orbit.ScriptExport.UNetScene\");\n        SetIsReplicatedByDefault(true);",
            "SetScriptType(TEXT(\"Orbit.ScriptExport.ANetPartOwner\"));\n        bReplicates = true;\n        bReplicateUsingRegisteredSubObjectList = true;",
            "CreateDefaultSubobject<UNetPartChild>",
            "virtual void Request_Implementation(int32 Amount)",
            "virtual bool IsSupportedForNetworking() const override { return true; }",
            "TObjectPtr<UNetObjectChild> Wallet = nullptr;",
            "DOREPLIFETIME(ANetObjectOwner, Wallet);",
            "void OnRep_Score(int32 Prior)",
            "this->NotifyScriptReplication(0, [this, orbitPrevious = Prior]()",
            "this->CallScriptFunction(0, orbitPrevious);",
            "void OnRep_Samples(const TArray<int32>& Previous)",
            "if (orbitFrame.Put(0, orbitPrevious))",
            "this->CallScriptFrame(",
            "orbitPrevious = TWeakObjectPtr<UNetObjectChild>(OldWallet)",
            "orbitPrevious = TWeakObjectPtr<AActor>(OldOwner)",
            "if (orbitFrame.Put(0, orbitPrevious.Get()))"
        ];
        foreach (string text in expected)
            if (!header.Contains(text)) throw new InvalidDataException($"Missing replicated subobject export: {text}");
        if (header.Contains("DOREPLIFETIME_CONDITION(UNetObjectChild, Score") ||
            header.Contains("DOREPLIFETIME_CONDITION(UNetPartChild, bReady"))
            throw new InvalidDataException("Inherited replication must remain on the declaring class.");
        const string shape = "orbit-actor-v2/Orbit.ScriptExport.ANetConditional|live:int32:Points=0|replicated:ro:|condition:OwnerOnly";
        if (new ScriptSurface(typeof(ANetConditional)).Schema != BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape))))
            throw new InvalidDataException("A lifetime condition must be part of the schema.");
        Reject("valid LifetimeCondition", typeof(ANetBadCondition));
        Reject("valid LifetimeCondition", typeof(ANetMissingReplication));
        Reject("exact property type", typeof(ANetRefNotify));
        Reject("exact property type", typeof(ANetManyNotify));
        Reject("Unsupported replicated property", typeof(UNetNested));
        Reject("Unsupported replicated property", typeof(ANetUnregistered));
        Console.WriteLine("PASS  conditional lifetime, typed previous RepNotify values, replicated component RPCs and UObject subobjects.");
    }

    private static void VerifyEditorNetworking(Type[] scripts)
    {
        using var manifest = JsonDocument.Parse(Manifest(scripts));
        var actors = manifest.RootElement.GetProperty("actors").EnumerateArray()
            .ToDictionary(actor => actor.GetProperty("nativeName").GetString()!, StringComparer.Ordinal);
        JsonElement Find(JsonElement actor, string key, string name) =>
            actor.GetProperty(key).EnumerateArray().Single(item => item.GetProperty("name").GetString() == name);
        var parent = actors[nameof(ANetScore)];
        var team = actors[nameof(ANetTeam)];
        var controller = actors[nameof(ANetController)];
        var values = actors[nameof(ANetValues)];
        var score = parent.GetProperty("fields")[0];
        var badge = Find(team, "fields", "bHasBadge");
        var leader = Find(team, "fields", "Leader");
        if (!score.GetProperty("live").GetBoolean() || !score.GetProperty("replicated").GetBoolean() ||
            !score.GetProperty("blueprintReadOnly").GetBoolean() || score.GetProperty("replicatedUsing").GetString() != "OnRep_Score" ||
            !badge.GetProperty("replicated").GetBoolean() || badge.TryGetProperty("blueprintReadOnly", out _) ||
            badge.TryGetProperty("replicatedUsing", out _) || leader.GetProperty("kind").GetString() != "TObjectPtr<ARefTarget>" ||
            !leader.GetProperty("blueprintReadOnly").GetBoolean() ||
            parent.GetProperty("schema").GetString() != new ScriptSurface(typeof(ANetScore)).Schema.ToString("X16") ||
            team.GetProperty("fields")[0].GetRawText() != score.GetRawText() ||
            team.GetProperty("functions").GetRawText() != parent.GetProperty("functions").GetRawText())
            throw new InvalidDataException("Replicated fields must keep their Blueprint access, notification and inherited slot order.");

        var notify = parent.GetProperty("functions")[0];
        var server = parent.GetProperty("functions")[1];
        var client = Find(controller, "functions", "Report");
        var multicast = Find(controller, "functions", "Announce");
        if (notify.GetProperty("kind").GetString() != "Callable" || notify.GetProperty("argument").GetString() != "" ||
            notify.TryGetProperty("reliable", out _) || notify.GetProperty("returnsInt").GetBoolean() ||
            server.GetProperty("kind").GetString() != "Server" || !server.GetProperty("reliable").GetBoolean() ||
            server.GetProperty("argument").GetString() != "Points" || server.GetProperty("returnsInt").GetBoolean() ||
            controller.GetProperty("actorBase").GetString() != "PlayerController" || !controller.GetProperty("defaultPlayer").GetBoolean() ||
            client.GetProperty("kind").GetString() != "Client" || client.TryGetProperty("reliable", out _) ||
            multicast.GetProperty("kind").GetString() != "NetMulticast" || !multicast.GetProperty("reliable").GetBoolean() ||
            multicast.GetProperty("result").GetString() != "void" ||
            !multicast.GetProperty("parameters").EnumerateArray().Select(p => p.GetProperty("type").GetString())
                .SequenceEqual(["FString", "int32"]))
            throw new InvalidDataException("Incorrect scalar or framed RPC roles, reliability or parameter layout.");

        var send = Find(values, "functions", "SyncValues");
        var pins = send.GetProperty("parameters").EnumerateArray().ToArray();
        var samples = Find(values, "fields", "Samples");
        var local = Find(values, "fields", "LocalValue");
        if (!samples.GetProperty("visibleInstanceOnly").GetBoolean() || !samples.GetProperty("blueprintReadOnly").GetBoolean() ||
            !samples.GetProperty("replicated").GetBoolean() || send.TryGetProperty("reliable", out _) ||
            pins.Any(p => p.GetProperty("direction").GetString() != "in") ||
            !pins.Select(p => p.GetProperty("type").GetString())
                .SequenceEqual(["float", "FVector", "TArray<int32>", "EProbeMode", "AActor*", "ARefTarget*"]) ||
            local.TryGetProperty("replicated", out _) || local.TryGetProperty("replicatedUsing", out _) ||
            local.TryGetProperty("blueprintReadOnly", out _))
            throw new InvalidDataException("Framed RPC values or optional property metadata changed.");
    }
}

[UClass]
public class ANetScore : AActor
{
    [GeneratedBinding, UProperty(ReplicatedUsing = nameof(OnRep_Score))] public int Score { get; set; }
    [UFunction] public void OnRep_Score() { }
    [GeneratedBinding, UFunction(Server = true, Reliable = true)] public void Submit(int points) { }
    private void Submit_Implementation(int points) => Score = points;
}

[UClass]
public sealed class ANetTeam : ANetScore
{
    [GeneratedBinding, UProperty(Replicated = true, BlueprintReadWrite = true)] public bool HasBadge { get; set; }
    [GeneratedBinding, UProperty(Replicated = true)] public ARefTarget? Leader { get; set; }
}

[UClass]
public sealed class UNetObserver : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public ANetTeam? Team { get; set; }
}

[UClass(DefaultPlayerController = true)]
public sealed class ANetController : APlayerController
{
    [GeneratedBinding, UFunction(Client = true)] public void Report(int delta) { }
    private void Report_Implementation(int delta) { }
    [GeneratedBinding, UFunction(NetMulticast = true, Reliable = true)] public void Announce(string message, int amount) { }
    private void Announce_Implementation(string message, int amount) { }
}

[UClass] public sealed class ANetDuplicate : AActor
{
    [GeneratedBinding, UProperty(Replicated = true, ReplicatedUsing = "Ping")] public int Score { get; set; }
}

[UClass] public sealed class ANetValues : AActor
{
    [GeneratedBinding, UProperty(Replicated = true, VisibleInstanceOnly = true)] public int[] Samples { get; set; } = [];
    [GeneratedBinding, UProperty(Replicated = true)] public EProbeMode Mode { get; set; }
    [GeneratedBinding, UProperty(Replicated = true)] public FVector Position { get; set; }
    [GeneratedBinding, UProperty(Replicated = true)] public string Label { get; set; } = "";
    [GeneratedBinding, UProperty(0, BlueprintReadWrite = true)] public int LocalValue { get; set; }
    [GeneratedBinding, UFunction(Server = true)]
    public void SyncValues(float fraction, FVector location, int[] data, EProbeMode phase, AActor? source, ARefTarget? target) { }
    private void SyncValues_Implementation(float fraction, FVector location, int[] data, EProbeMode phase, AActor? source, ARefTarget? target) { }
}

[UClass] public sealed class ANetReservedRpc : ANetScore
{
    [GeneratedBinding, UFunction(Server = true)] public void SendValue(int self) { }
    private void SendValue_Implementation(int self) { }
}
[UClass] public sealed class ANetSnapshot : AActor
{
    [UProperty(Replicated = true)] public int Score { get; set; }
}
[UClass] public sealed class ANetMap : AActor
{
    [GeneratedBinding, UProperty(Replicated = true)] public Dictionary<int, int> Scores { get; set; } = [];
}
[UClass] public sealed class UNetSave : USaveGame
{
    [GeneratedBinding, UProperty(Replicated = true)] public int Score { get; set; }
}
[UStruct] public struct FNetData
{
    [UProperty(Replicated = true)] public int Score { get; set; }
}
[UClass] public sealed class ANetUnknownNotify : AActor
{
    [GeneratedBinding, UProperty(ReplicatedUsing = "X, meta=(Bad)")] public int Score { get; set; }
}
[UClass] public sealed class ANetBadNotify : AActor
{
    [GeneratedBinding, UProperty(ReplicatedUsing = nameof(Ping))] public int Score { get; set; }
    [UFunction] public void Ping(float delta) { }
}
[UClass] public sealed class ANetMixed : AActor
{
    [UFunction(Server = true, Client = true)] public void Ping() { }
}
[UClass] public sealed class ANetReliableOnly : AActor
{
    [UFunction(Reliable = true)] public void Ping() { }
}
[UClass] public sealed class ANetEvent : AActor
{
    [UFunction(Client = true, BlueprintNativeEvent = true)] public void Ping() { }
}
[UClass] public sealed class ANetReturn : AActor
{
    [GeneratedBinding, UFunction(Server = true)] public int Ping() => 0;
}
[UClass] public sealed class ANetOut : AActor
{
    [GeneratedBinding, UFunction(Server = true)] public void Ping(out int value) => value = 0;
}
[UClass] public sealed class ANetMissing : AActor
{
    [GeneratedBinding, UFunction(Client = true)] public void Ping() { }
}
[UClass] public sealed class UNetRpc : UObject
{
    [GeneratedBinding, UFunction(NetMulticast = true)] public void Ping() { }
}
[UClass] public sealed class ANetConditional : AActor
{
    [GeneratedBinding, UProperty(Replicated = true, Condition = LifetimeCondition.OwnerOnly)]
    public int Points { get; set; }
}
[UClass] public sealed class ANetPrevious : AActor
{
    [GeneratedBinding, UProperty(ReplicatedUsing = nameof(OnRep_Samples))] public int[] Samples { get; set; } = [];
    [GeneratedBinding, UProperty(ReplicatedUsing = nameof(OnRep_Target))] public AActor? Target { get; set; }
    [UFunction] public void OnRep_Samples(int[] previous) { }
    [UFunction] public void OnRep_Target(AActor? oldOwner) { }
}
[UClass] public class UNetObject : UObject
{
    [GeneratedBinding, UProperty(ReplicatedUsing = nameof(OnRep_Score), Condition = LifetimeCondition.SkipOwner)]
    public int Score { get; set; }
    [UFunction] public void OnRep_Score(int prior) { }
}
[UClass] public sealed class UNetObjectChild : UNetObject { }
[UClass] public sealed class ANetObjectOwner : AActor
{
    [GeneratedBinding, UProperty(ReplicatedUsing = nameof(OnRep_Wallet))] public UNetObjectChild? Wallet { get; set; }
    [UFunction] public void OnRep_Wallet(UNetObjectChild? oldWallet) { }
}
[UClass] public class UNetPart : UActorComponent
{
    [GeneratedBinding, UProperty(Replicated = true, Condition = LifetimeCondition.InitialOnly)]
    public bool Ready { get; set; }
}
[UClass] public sealed class UNetPartChild : UNetPart { }
[UClass] public sealed class UNetScene : USceneComponent
{
    [GeneratedBinding, UFunction(Server = true, Reliable = true)] public void Request(int amount) { }
    private void Request_Implementation(int amount) { }
}
[UClass] public sealed class ANetPartOwner : AActor
{
    [DefaultComponent] public UNetPartChild Counter { get; private set; } = null!;
}
[UClass] public sealed class ANetBadCondition : AActor
{
    [GeneratedBinding, UProperty(Replicated = true, Condition = (LifetimeCondition)16)] public int Score { get; set; }
}
[UClass] public sealed class ANetMissingReplication : AActor
{
    [GeneratedBinding, UProperty(0, BlueprintReadWrite = true, Condition = LifetimeCondition.OwnerOnly)]
    public int Score { get; set; }
}
[UClass] public sealed class ANetRefNotify : AActor
{
    [GeneratedBinding, UProperty(ReplicatedUsing = nameof(Ping))] public int Score { get; set; }
    [UFunction] public void Ping(ref int previous) { }
}
[UClass] public sealed class ANetManyNotify : AActor
{
    [GeneratedBinding, UProperty(ReplicatedUsing = nameof(Ping))] public int Score { get; set; }
    [UFunction] public void Ping(int previous, int extra) { }
}
[UClass] public sealed class UNetNested : UObject
{
    [GeneratedBinding, UProperty(Replicated = true)] public UNetObject? Nested { get; set; }
}
[UClass] public sealed class ANetUnregistered : AActor
{
    [GeneratedBinding, UProperty(Replicated = true)] public UNetSave? Transient { get; set; }
}
#endif
