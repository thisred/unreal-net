#if !ORBIT_STANDALONE
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyActorDefaults()
    {
        Type[] selected = [typeof(ADefaultRoom), typeof(ATaggedPawn)];
        var editor = new EditorSchema();
        string header = Program.Generate(selected, editor, report: false);
        using var manifest = JsonDocument.Parse(editor.Serialize(selected));
        if (manifest.RootElement.GetProperty("actors").GetArrayLength() != 0 ||
            !header.Contains("ADefaultRoom() : Super(FName(TEXT(\"Facility\")))") ||
            !header.Contains("AActor::Tags.AddUnique(FName(TEXT(\"Example.Room\")));") ||
            !header.Contains("AActor::PrimaryActorTick.TickGroup = TG_PrePhysics;") ||
            !header.Contains("IOrbitManagedOwner::SetScriptTickGroup(TG_PrePhysics);") ||
            !header.Contains("AActor::Tags.AddUnique(FName(TEXT(\"Hero\")));") ||
            header.Contains("ATaggedPawn() : Super") || header.Contains("TG_Inherit"))
            throw new InvalidDataException("Expected native actor defaults in the static schema.");
        Reject("[ActorDefaults] requires", typeof(UnmarkedRoom));
        Reject("RootName requires", typeof(ARenamedCapsule));
        Reject("conflicting RootName", typeof(AClashingRoot));
        Reject("conflicting RootName", typeof(AClashingBridge));
        Reject("duplicate actor tag", typeof(ADuplicateTag));
        Reject("Invalid or duplicate actor tag", typeof(AUnsafeTag));
        Reject("Invalid TickGroup", typeof(AInvalidTickGroup));
        Console.WriteLine("PASS  native actor tags, root names, script tick groups and static editor schema.");
    }
}

[UClass, ActorDefaults(Tags = new[] { "Example.Room" }, RootName = "Facility", TickGroup = ScriptTickGroup.PrePhysics)]
public sealed class ADefaultRoom : AActor { }

[UClass, ActorDefaults(Tags = new[] { "Hero" })]
public sealed class ATaggedPawn : APawn { }

[ActorDefaults(RootName = "Room")]
public sealed class UnmarkedRoom { }

[UClass, ActorDefaults(RootName = "Body")]
public sealed class ARenamedCapsule : ACharacter { }

[UClass, ActorDefaults(RootName = "part")]
public sealed class AClashingRoot : AActor
{
    [DefaultComponent] public USceneComponent Part { get; private set; } = null!;
}

[UClass, ActorDefaults(RootName = "OrbitActorBridge")]
public sealed class AClashingBridge : AActor { }

[UClass, ActorDefaults(Tags = new[] { "Room", "ROOM" })]
public sealed class ADuplicateTag : AActor { }

[UClass, ActorDefaults(Tags = new[] { "Room\"One" })]
public sealed class AUnsafeTag : AActor { }

[UClass, ActorDefaults(TickGroup = (ScriptTickGroup)999)]
public sealed class AInvalidTickGroup : AActor { }
#endif
