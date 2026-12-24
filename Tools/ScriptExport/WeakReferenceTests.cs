#if !ORBIT_STANDALONE
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyWeakReferences()
    {
        Type[] types = [typeof(AWeakLinks), typeof(UWeakOwner)];
        VerifyDynamicReferences(types);
        string header = Program.Generate(types, report: false);
        foreach (string token in new[] { "TWeakObjectPtr<UWeakOwner> Record;", "TWeakObjectPtr<AWeakLinks> Peer;",
                     "TWeakObjectPtr<UActorComponent> Part;", "FOrbitScriptBuffer::TransferWeak(" })
            if (!header.Contains(token)) throw new InvalidDataException($"Missing weak field {token}.");
        if (!new ScriptSurface(typeof(AWeakLinks)).ObjectReferences.SetEquals([typeof(UWeakOwner)]) ||
            default(TWeakObjectPtr<AActor>).Get() != null || !new TWeakObjectPtr<UObject>(null).IsNull)
            throw new InvalidDataException("Weak reference targets must retain their script type but not an object.");
        Reject("not included in this export", typeof(AWeakLinks));
        Reject("Unsupported weak reference target", typeof(AWrongWeakType));
        Reject("Unsupported Blueprint argument", typeof(AWeakInFunction));
        Reject("Unsupported replicated property", typeof(AWeakReplicated));
        Console.WriteLine("PASS  weak object, actor and component fields, dependency tracking and unsupported weak pins.");
    }
}

[UClass]
public sealed class AWeakLinks : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TWeakObjectPtr<UWeakOwner> Record { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TWeakObjectPtr<UActorComponent> Part { get; set; }
}

[UClass]
public sealed class UWeakOwner : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TWeakObjectPtr<AWeakLinks> Peer { get; set; }
}

[UClass]
public sealed class AWrongWeakType : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TWeakObjectPtr<string> WrongType { get; set; }
}

[UClass] public sealed class AWeakInFunction : AActor { [UFunction] public TWeakObjectPtr<AActor> GetBad() => default; }
[UClass] public sealed class AWeakReplicated : AActor
{
    [GeneratedBinding, UProperty(Replicated = true)] public TWeakObjectPtr<AActor> BadTarget { get; set; }
}
#endif
