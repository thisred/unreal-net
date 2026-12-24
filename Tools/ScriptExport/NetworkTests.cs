#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyNetworking()
    {
        Type[] family = [typeof(ANetScore), typeof(ANetTeam), typeof(ARefTarget), typeof(UNetObserver)];
        Type[] controller = [typeof(ANetController)];
        VerifyReferenceGroups(family, typeof(ANetScore), typeof(ANetTeam), typeof(ARefTarget));
        VerifyNativeReferences(controller);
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
        Reject("Actor property", typeof(UNetObject));
        Reject("Actor property", typeof(FNetData));
        Reject("parameterless [UFunction]", typeof(ANetUnknownNotify));
        Reject("parameterless [UFunction]", typeof(ANetBadNotify));
        Reject("exactly one of Server", typeof(ANetMixed));
        Reject("exactly one of Server", typeof(ANetReliableOnly));
        Reject("exactly one of Server", typeof(ANetEvent));
        Reject("public partial void RPC", typeof(ANetReturn));
        Reject("Unsupported RPC parameter", typeof(ANetOut));
        Reject("Missing or invalid", typeof(ANetMissing));
        Reject("RPC requires a [UClass] Actor", typeof(UNetRpc));
        Console.WriteLine("PASS  native replicated properties, initial RepNotify, RPC kinds, reliability, slots and dependency closure.");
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
[UClass] public sealed class ANetSnapshot : AActor
{
    [UProperty(Replicated = true)] public int Score { get; set; }
}
[UClass] public sealed class ANetMap : AActor
{
    [GeneratedBinding, UProperty(Replicated = true)] public Dictionary<int, int> Scores { get; set; } = [];
}
[UClass] public sealed class UNetObject : UObject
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
    [UFunction] public void Ping(int delta) { }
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
[UClass] public sealed class UNetRpc : UActorComponent
{
    [GeneratedBinding, UFunction(NetMulticast = true)] public void Ping() { }
}
#endif
