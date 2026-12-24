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
        if (manifest.RootElement.GetProperty("actors").GetArrayLength() != 0 ||
            manifest.RootElement.GetProperty("staticHash").GetString() != Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(header))))
        {
            throw new InvalidDataException("Actors with native component constructors must be in the static editor schema.");
        }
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
        Console.WriteLine("PASS  native default components, attachment order, component slots, schema and invalid declarations.");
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
            manifest.RootElement.GetProperty("actors").GetArrayLength() != 0 ||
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
