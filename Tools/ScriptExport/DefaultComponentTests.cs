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
    private static void VerifyDefaultComponents()
    {
        Type[] types = [typeof(ADefaultParts)];
        var editor = new EditorSchema();
        string header = Program.Generate(types, editor, report: false);
        var surface = new ScriptSurface(types[0]);
        const string shape = "orbit-actor-v2/Orbit.ScriptExport.ADefaultParts|read:int32:Charges=7" +
            "|component:UBoxComponent:Sensor:|component:USceneComponent:Pivot:Sensor" +
            "|component:UCameraComponent:Eye:Pivot|component:UPhysicsHandleComponent:Handle:" +
            "|component:UStaticMeshComponent:Mesh:Sensor" +
            "|component:UChildActorComponent:Weapon:Pivot";
        ulong schema = BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape)));
        if (surface.Schema != schema || !header.Contains($"case -1: Out = 0x{schema:X16}ULL;") ||
            !header.Contains("case 0: Out = static_cast<uint32>(Charges);") ||
            !header.Contains("this->Sensor->SetupAttachment(GetRootComponent());") ||
            !header.Contains("this->Pivot->SetupAttachment(this->Sensor.Get());") ||
            !header.Contains("this->Eye->SetupAttachment(this->Pivot.Get());") ||
            header.Contains("this->Handle->SetupAttachment("))
        {
            throw new InvalidDataException("Unexpected native component layout, parent or script slot.");
        }
        int generated = header.IndexOf("#include \"OrbitScriptTypes.generated.h\"", StringComparison.Ordinal);
        int last = generated;
        for (int i = 0; i < surface.Components.Count; i++)
        {
            var part = surface.Components[i];
            int include = header.IndexOf($"#include \"{part.Header}\"", StringComparison.Ordinal);
            int create = header.IndexOf($"this->{part.Name} = CreateDefaultSubobject<{part.NativeType}>(TEXT(\"{part.Name}\"));",
                StringComparison.Ordinal);
            if (include < 0 || include >= generated || create <= last ||
                !header.Contains("UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = \"Orbit|ADefaultParts\")\n" +
                    $"    TObjectPtr<{part.NativeType}> {part.Name};") ||
                !header.Contains($"case {1 + i}: return this->ReadDefaultComponent(this->{part.Name}.Get(), Out);"))
            {
                throw new InvalidDataException($"Missing or out-of-order native component {part.Name}.");
            }
            last = create;
        }
        using var manifest = JsonDocument.Parse(editor.Serialize(types));
        var actor = manifest.RootElement.GetProperty("actors")[0];
        var parts = actor.GetProperty("defaultComponents").EnumerateArray().ToArray();
        if (actor.GetProperty("fields").GetArrayLength() != 1 ||
            !parts.Select(p => p.GetProperty("name").GetString()).SequenceEqual(surface.Components.Select(c => c.Name)) ||
            !parts.Select(p => p.GetProperty("type").GetString()).SequenceEqual(surface.Components.Select(c => c.NativeType)) ||
            !parts.Select(p => p.GetProperty("parent").GetString()).SequenceEqual(surface.Components.Select(c => c.Parent ?? "")) ||
            !parts.Select(p => p.GetProperty("scene").GetBoolean()).SequenceEqual(surface.Components.Select(c => c.IsScene)) ||
            parts.Any(p => p.GetProperty("root").GetBoolean()))
        {
            throw new InvalidDataException("Editor default components must follow the native slot and attachment order.");
        }
        VerifyDynamicReferences(types);
        VerifyComponentRoot();
        Reject("requires a [UClass]", typeof(InvalidComponentScript));
        Reject("Unsupported default component", typeof(AInvalidPartType));
        Reject("private setter", typeof(AWritablePart));
        Reject("cannot be combined", typeof(ADoublePart));
        Reject("duplicate UE member", typeof(AConflictingPart));
        Reject("Reserved or invalid", typeof(AReservedPart));
        Reject("Unknown default component parent", typeof(AUnknownParent));
        Reject("attachment cycle", typeof(ACyclicParts));
        Reject("Only scene components", typeof(AAttachedHandle));
        Reject("must be a scene component", typeof(AHandleAsParent));
        VerifyActorClassProperties();
        Console.WriteLine("PASS  dynamic and native default components, inherited roots, attachment order, slots and invalid declarations.");
    }

    private static void VerifyComponentRoot()
    {
        Type[] types = [typeof(ARootParts), typeof(ARootLeaf), typeof(UEditorSocket)];
        VerifyDynamicReferences(types);
        using var manifest = JsonDocument.Parse(Manifest(types));
        var actors = manifest.RootElement.GetProperty("actors");
        var parts = actors[0].GetProperty("defaultComponents");
        var inherited = actors[1].GetProperty("defaultComponents");
        string header = Program.Generate(types, report: false);
        const string shape = "orbit-actor-v2/Orbit.ScriptExport.ARootParts|abstract" +
            "|component:UEditorSocket:Pivot:|root|managed-scene:Orbit.ScriptExport.UEditorSocket" +
            "|component:UCameraComponent:Eye:";
        ulong schema = BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape)));
        if (actors[1].GetProperty("schema").GetString() != schema.ToString("X16") ||
            actors[0].GetProperty("references")[0].GetString() != typeof(UEditorSocket).FullName ||
            parts.GetArrayLength() != 3 || inherited.GetArrayLength() != 2 ||
            parts[0].GetRawText() != inherited[0].GetRawText() || parts[1].GetRawText() != inherited[1].GetRawText() ||
            parts[0].GetRawText() != """{"name":"Pivot","type":"UEditorSocket","parent":"","root":true,"scene":true}""" ||
            parts[2].GetProperty("parent").GetString() != "Eye" ||
            !header.Contains("ARootParts() : Super(NAME_None)") || header.Contains("ARootLeaf() : Super(") ||
            header.Split("AActor::SetRootComponent(this->Pivot.Get());").Length != 2 ||
            header.Contains("this->Pivot->SetupAttachment(") ||
            header.IndexOf("AActor::SetRootComponent(", StringComparison.Ordinal) >=
                header.IndexOf("this->Eye->SetupAttachment(GetRootComponent());", StringComparison.Ordinal) ||
            !header.Contains("case 1: return this->ReadDefaultComponent(this->Pivot.Get(),") ||
            !header.Contains("case 3: return this->ReadDefaultComponent(this->Sensor.Get(),"))
            throw new InvalidDataException("Explicit scene root, inherited components or child property slots diverged between editor and native code.");
        Reject("Only one default component", typeof(ADoubleRoot));
        Reject("scene component without Parent", typeof(ANonSceneRoot));
        Reject("scene component without Parent", typeof(AParentedRoot));
        Reject("direct subclass", typeof(APawnRoot));
        Reject("direct subclass", typeof(ASimpleParent), typeof(ALeafRoot));
        Reject("RootName conflicts", typeof(ANamedRoot));
        Reject("Duplicate generated UE class", typeof(AOrbitBlueprintRootActor));
        VerifyDynamicReferences(typeof(ACameraWithDefaults));
        VerifyNativeReferences([typeof(ASceneNameConflict)], [typeof(ASlotCountConflict)]);
    }

    private static void VerifyActorClassProperties()
    {
        Type[] types = [typeof(AClassPicker), typeof(ADefaultParts)];
        var editor = new EditorSchema();
        string header = Program.Generate(types, editor, report: false);
        using var manifest = JsonDocument.Parse(editor.Serialize(types));
        var picker = new ScriptSurface(typeof(AClassPicker));
        const string shape = "orbit-actor-v2/Orbit.ScriptExport.AClassPicker|read:int32:Amount=2" +
            "|actor-class:Any:|actor-class:Part:Orbit.ScriptExport.ADefaultParts";
        if (picker.Schema != BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape))) ||
            manifest.RootElement.GetProperty("actors").GetArrayLength() != 1 ||
            manifest.RootElement.GetProperty("actors")[0].GetProperty("nativeName").GetString() != nameof(ADefaultParts) ||
            !header.Contains("TSubclassOf<AActor> Any;") || !header.Contains("TSubclassOf<AActor> Part;") ||
            !header.Contains("case 0: Out = static_cast<uint32>(Amount);"))
            throw new InvalidDataException("Actor class pickers need native fields and stable property slots.");
        Reject("private setter", typeof(AWritableSelection));
        Reject("project [UClass]", typeof(ABadSelectionType));
        Reject("without other property markers", typeof(ADoubleSelectionProperty));
        Reject("without other property markers", typeof(ASelectionComponent));
        Console.WriteLine("PASS  nullable actor class pickers, type constraints and invalid declarations.");
    }
}

[UClass] public abstract class ARootParts : AActor<int>
{
    [DefaultComponent] public UCameraComponent Eye { get; private set; } = null!;
    [DefaultComponent(Root = true)] public UEditorSocket Pivot { get; private set; } = null!;
}
[UClass] public sealed class ARootLeaf : ARootParts
{
    [UProperty(2)] public int Charges { get; private set; }
    [DefaultComponent(Parent = nameof(Eye))] public UBoxComponent Sensor { get; private set; } = null!;
}
[UClass] public sealed class ADoubleRoot : AActor
{
    [DefaultComponent(Root = true)] public UBoxComponent First { get; private set; } = null!;
    [DefaultComponent(Root = true)] public USceneComponent Second { get; private set; } = null!;
}
[UClass] public sealed class ANonSceneRoot : AActor
{
    [DefaultComponent(Root = true)] public UPhysicsHandleComponent Handle { get; private set; } = null!;
}
[UClass] public sealed class AParentedRoot : AActor
{
    [DefaultComponent] public USceneComponent Pivot { get; private set; } = null!;
    [DefaultComponent(Root = true, Parent = nameof(Pivot))] public UBoxComponent Sensor { get; private set; } = null!;
}
[UClass] public sealed class APawnRoot : APawn
{
    [DefaultComponent(Root = true)] public USceneComponent Pivot { get; private set; } = null!;
}
[UClass] public sealed class ALeafRoot : ASimpleParent
{
    [DefaultComponent(Root = true)] public USceneComponent Pivot { get; private set; } = null!;
}
[UClass, ActorDefaults(RootName = "Other")] public sealed class ANamedRoot : AActor
{
    [DefaultComponent(Root = true)] public USceneComponent Pivot { get; private set; } = null!;
}
[UClass] public sealed class ACameraWithDefaults : AActor
{
    [DefaultComponent, CameraDefaults(Z = 1)] public UCameraComponent Eye { get; private set; } = null!;
}
[UClass] public sealed class ASceneNameConflict : AActor
{
    [DefaultComponent] public USceneComponent DefaultSceneRoot { get; private set; } = null!;
}
[UClass] public sealed class ASlotCountConflict : AActor
{
    [UProperty(0)] public int ManagedDefaultComponentCount { get; private set; }
}
[UClass] public sealed class AOrbitBlueprintRootActor : AActor { }

[UClass]
public sealed class AClassPicker : AActor
{
    [ActorClassProperty] public ActorClass? Any { get; private set; }
    [ActorClassProperty(typeof(ADefaultParts))] public ActorClass? Part { get; private set; }
    [UProperty(2)] public int Amount { get; private set; }
}

[UClass]
public sealed class AWritableSelection : AActor
{
    [ActorClassProperty] public ActorClass? Choice { get; set; }
}

[UClass]
public sealed class ABadSelectionType : AActor
{
    [ActorClassProperty(typeof(UCameraComponent))] public ActorClass? Choice { get; private set; }
}

[UClass]
public sealed class ADoubleSelectionProperty : AActor
{
    [ActorClassProperty, UProperty] public ActorClass? Choice { get; private set; }
}

[UClass]
public sealed class ASelectionComponent : AActor
{
    [ActorClassProperty, DefaultComponent] public ActorClass? Choice { get; private set; }
}

[UClass]
public sealed class ADefaultParts : AActor
{
    [UProperty(7)] public int Charges { get; private set; }
    [DefaultComponent(Parent = nameof(Pivot))] public UCameraComponent Eye { get; private set; } = null!;
    [DefaultComponent] public UPhysicsHandleComponent Handle { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(Sensor))] public UStaticMeshComponent Mesh { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(Sensor))] public USceneComponent Pivot { get; private set; } = null!;
    [DefaultComponent] public UBoxComponent Sensor { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(Pivot))] public UChildActorComponent Weapon { get; private set; } = null!;
}

[OrbitScript]
public sealed class InvalidComponentScript : ActorScript<int>
{
    [DefaultComponent] public UBoxComponent Part { get; private set; } = null!;
}

[UClass]
public sealed class AInvalidPartType : AActor
{
    [DefaultComponent] public UPrimitiveComponent Part { get; private set; } = null!;
}

[UClass]
public sealed class AWritablePart : AActor
{
    [DefaultComponent] public UBoxComponent Part { get; set; } = null!;
}

[UClass]
public sealed class ADoublePart : AActor
{
    [DefaultComponent, UProperty] public USceneComponent Part { get; private set; } = null!;
}

[UClass]
public sealed class AConflictingPart : AActor
{
    [UProperty(true)] public bool Enabled { get; private set; }
    [DefaultComponent] public UBoxComponent bEnabled { get; private set; } = null!;
}

[UClass]
public sealed class AReservedPart : AActor
{
    [DefaultComponent] public USceneComponent OrbitRoot { get; private set; } = null!;
}

[UClass]
public sealed class AUnknownParent : AActor
{
    [DefaultComponent(Parent = "Missing")] public UBoxComponent Part { get; private set; } = null!;
}

[UClass]
public sealed class ACyclicParts : AActor
{
    [DefaultComponent(Parent = nameof(B))] public UBoxComponent A { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(A))] public UBoxComponent B { get; private set; } = null!;
}

[UClass]
public sealed class AAttachedHandle : AActor
{
    [DefaultComponent] public USceneComponent Pivot { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(Pivot))] public UPhysicsHandleComponent Handle { get; private set; } = null!;
}

[UClass]
public sealed class AHandleAsParent : AActor
{
    [DefaultComponent] public UPhysicsHandleComponent Handle { get; private set; } = null!;
    [DefaultComponent(Parent = nameof(Handle))] public USceneComponent Pivot { get; private set; } = null!;
}
#endif
