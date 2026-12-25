#if !ORBIT_STANDALONE
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyNativeObjectBases()
    {
        Reject("directly derive from UGameplayAbility", typeof(UInvalidServerAbility));
        Reject("directly derive from UGameplayEffect", typeof(UInvalidTimedEffect));
        Reject("requires a UBTTaskNode base", typeof(UBadBehavior));
        Reject("requires a UAttributeSet base", typeof(UBadAttribute));
        Reject("Expected a timed effect", typeof(UBadModifier));
        Reject("directly derive from UGameplayAbility", typeof(UBadTask));
        Type[] family = [typeof(UBaseRecord), typeof(UDerivedRecord)];
        VerifyReferenceGroups([.. family, typeof(USaveObserver)], family);
        string header = Program.Generate(family, report: false);
        foreach (var token in new[] { "#include \"GameFramework/SaveGame.h\"",
            "UBaseRecord : public USaveGame, public IOrbitObjectBinding",
            "UDerivedRecord : public UBaseRecord", "default: return Super::WriteScriptValue(" })
            if (!header.Contains(token)) throw new InvalidDataException($"Missing native object binding {token}.");
        if (new ScriptSurface(typeof(UBaseRecord)).ManagedBase != null ||
            new ScriptSurface(typeof(UDerivedRecord)).ManagedBase != typeof(UBaseRecord))
            throw new InvalidDataException("Incorrect native and managed parent distinction.");
        Console.WriteLine("PASS  direct native object roots, inherited slots and dynamic consumers.");
    }
}

[UClass, BehaviorTask("Run")] public sealed class UBadBehavior : UObject { }
[UClass, GameplayAttribute("Health", 12)] public sealed class UBadAttribute : UObject { }
[UClass, GameplayModifier(typeof(UBaseRecord), "Unknown", 1)] public sealed class UBadModifier : UObject { }
[UClass, DelayedServerAbility(.25f)] public sealed class UBadTask : UObject { }
[UClass, InstantServerAbility] public sealed class UInvalidServerAbility : UObject { }
[UClass, TimedGameplayEffect(1f)] public sealed class UInvalidTimedEffect : USaveGame { }

[UClass] public class UBaseRecord : USaveGame
{
    [GeneratedBinding, UProperty(0, BlueprintReadWrite = true)] public int Count { get; set; }
}

[UClass] public sealed class UDerivedRecord : UBaseRecord
{
    [GeneratedBinding, UProperty(0, BlueprintReadWrite = true)] public int LevelCount { get; set; }
}

[UClass] public sealed class USaveObserver : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UBaseRecord? Entry { get; set; }
}
#endif
