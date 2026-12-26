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
    private static void VerifyActorDefaults()
    {
        Type[] selected = [typeof(ADefaultRoom), typeof(ATaggedRoom), typeof(ALateRoom), typeof(AInheritedRoom),
            typeof(ATaggedPawn), typeof(AEmptyDefaults), typeof(ATaggedPart), typeof(ANamedOrbitRoot)];
        VerifyDynamicReferences(selected);
        var editor = new EditorSchema();
        string header = Program.Generate(selected, editor, report: false);
        using var manifest = JsonDocument.Parse(editor.Serialize(selected));
        var actors = manifest.RootElement.GetProperty("actors").EnumerateArray()
            .ToDictionary(a => a.GetProperty("nativeName").GetString()!);
        string Defaults(string name) => actors[name].GetProperty("actorDefaults").GetRawText();
        if (Defaults(nameof(ADefaultRoom)) != """{"rootName":"Facility","tags":["Example.Room"],"tickGroup":"PrePhysics"}""" ||
            Defaults(nameof(ATaggedRoom)) != """{"rootName":"Facility","tags":["Example.Room","Wing"],"tickGroup":"PrePhysics"}""" ||
            Defaults(nameof(ALateRoom)) != """{"rootName":"Facility","tags":["Example.Room","Wing"],"tickGroup":"PostPhysics"}""" ||
            Defaults(nameof(AInheritedRoom)) != Defaults(nameof(ALateRoom)) ||
            Defaults(nameof(ATaggedPawn)) != """{"rootName":"","tags":["Hero"],"tickGroup":"Inherit"}""" ||
            Defaults(nameof(ANamedOrbitRoot)) != """{"rootName":"OrbitRoot","tags":[],"tickGroup":"Inherit"}""" ||
            actors[nameof(AEmptyDefaults)].TryGetProperty("actorDefaults", out _) ||
            actors[nameof(ALateRoom)].GetProperty("defaultComponents")[1].GetProperty("parent").GetString() != "Pivot" ||
            !actors[nameof(ATaggedPart)].GetProperty("defaultComponents")[0].GetProperty("root").GetBoolean() ||
            Defaults(nameof(ATaggedPart)) != """{"rootName":"","tags":["Part"],"tickGroup":"Inherit"}""")
            throw new InvalidDataException("Effective Actor defaults must preserve root, tag order and tick overrides without changing component slots.");

        static string Hash(string shape) =>
            BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape))).ToString("X16");
        if (actors[nameof(ADefaultRoom)].GetProperty("schema").GetString() !=
                Hash("orbit-actor-v2/Orbit.ScriptExport.ADefaultRoom|actor-defaults:Facility:PrePhysics:Example.Room") ||
            actors[nameof(AEmptyDefaults)].GetProperty("schema").GetString() !=
                Hash("orbit-actor-v2/Orbit.ScriptExport.AEmptyDefaults"))
            throw new InvalidDataException("Only effective actor settings must change the script schema.");

        if (!header.Contains("ADefaultRoom() : Super(FName(TEXT(\"Facility\")))") ||
            !header.Contains("AActor::Tags.AddUnique(FName(TEXT(\"Example.Room\")));") ||
            !header.Contains("AActor::PrimaryActorTick.TickGroup = TG_PrePhysics;") ||
            !header.Contains("IOrbitManagedOwner::SetScriptTickGroup(TG_PrePhysics);") ||
            !header.Contains("AActor::Tags.AddUnique(FName(TEXT(\"Hero\")));") ||
            !header.Contains("IOrbitManagedOwner::SetScriptTickGroup(TG_PostPhysics);") ||
            !header.Contains("ATaggedPart() : Super(NAME_None)") || header.Contains("ATaggedRoom() : Super") ||
            header.Contains("ATaggedPawn() : Super") || header.Contains("TG_Inherit"))
            throw new InvalidDataException("Expected native constructors to apply only the defaults declared at each level.");
        VerifyNativeReferences([typeof(AHyphenRoot)], [typeof(AReservedSceneRoot)], [typeof(AReservedActorRoot)],
            [typeof(ADefaultRoom), typeof(AFieldWithRootName)], [typeof(ADefaultRoom), typeof(ACallWithRootName)]);
        Reject("inherited RootName", typeof(ADefaultRoom), typeof(AComponentWithRootName));
        Reject("[ActorDefaults] requires", typeof(UnmarkedRoom));
        Reject("RootName requires", typeof(ARenamedCapsule));
        Reject("conflicting RootName", typeof(AClashingRoot));
        Reject("conflicting RootName", typeof(AClashingBridge));
        Reject("duplicate actor tag", typeof(ADuplicateTag));
        Reject("Invalid or duplicate actor tag", typeof(AUnsafeTag));
        Reject("Invalid TickGroup", typeof(AInvalidTickGroup));
        VerifyNativeReferences([typeof(ABlueprintScene)], [typeof(ABlueprintPawn)]);
        string migrated = Program.Generate([typeof(ABlueprintScene), typeof(ABlueprintPawn)], report: false);
        if (!migrated.Contains("ABlueprintScene() : Super(NAME_None)") ||
            !migrated.Contains("ABlueprintPawn() : Super(NAME_None)"))
            throw new InvalidDataException("Opted-in actors and pawns must leave the root to the Blueprint.");
        Reject("BlueprintRoot requires", typeof(ADuplicateRoot));
        Console.WriteLine("PASS  dynamic and native Actor defaults, inherited tags and tick groups, safe root names and component slots.");
    }
}

[UClass, ActorDefaults(Tags = new[] { "Example.Room" }, RootName = "Facility", TickGroup = ScriptTickGroup.PrePhysics)]
public class ADefaultRoom : AActor { }

[UClass, ActorDefaults(Tags = new[] { "example.room", "Wing" })]
public class ATaggedRoom : ADefaultRoom
{
    [DefaultComponent] public USceneComponent Pivot { get; private set; } = null!;
}

[UClass, ActorDefaults(TickGroup = ScriptTickGroup.PostPhysics)]
public class ALateRoom : ATaggedRoom
{
    [DefaultComponent(Parent = nameof(Pivot))] public UBoxComponent Window { get; private set; } = null!;
}

[UClass] public sealed class AInheritedRoom : ALateRoom { }
[UClass, ActorDefaults] public sealed class AEmptyDefaults : AActor { }
[UClass, ActorDefaults(BlueprintRoot = true)] public sealed class ABlueprintScene : AActor { }
[UClass, ActorDefaults(BlueprintRoot = true)] public sealed class ABlueprintPawn : APawn { }
[UClass, ActorDefaults(BlueprintRoot = true, RootName = "Conflict")] public sealed class ADuplicateRoot : AActor { }
[UClass, ActorDefaults(RootName = "OrbitRoot")] public sealed class ANamedOrbitRoot : AActor { }
[UClass, ActorDefaults(Tags = new[] { "Part" })] public sealed class ATaggedPart : AActor
{
    [DefaultComponent(Root = true)] public USceneComponent Body { get; private set; } = null!;
}

[UClass, ActorDefaults(RootName = "Room-Root")] public sealed class AHyphenRoot : AActor { }
[UClass, ActorDefaults(RootName = "DefaultSceneRoot")] public sealed class AReservedSceneRoot : AActor { }
[UClass, ActorDefaults(RootName = "Tags")] public sealed class AReservedActorRoot : AActor { }
[UClass] public sealed class AFieldWithRootName : ADefaultRoom
{
    [UProperty(0)] public int Facility { get; private set; }
}
[UClass] public sealed class ACallWithRootName : ADefaultRoom
{
    [UFunction] public void Facility() { }
}
[UClass] public sealed class AComponentWithRootName : ADefaultRoom
{
    [DefaultComponent] public USceneComponent FACILITY { get; private set; } = null!;
}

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
