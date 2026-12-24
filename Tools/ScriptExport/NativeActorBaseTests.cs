#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyNativeActorBases()
    {
        Type[] native = [typeof(ANativePanel), typeof(ABrightPanel), typeof(ANativeLens)];
        VerifyReferenceGroups([.. native, typeof(ACameraConsumer)], native);
        string header = Program.Generate(native, report: false);
        var panel = new ScriptSurface(typeof(ANativePanel));
        var child = new ScriptSurface(typeof(ABrightPanel));
        const string shape = "orbit-actor-v2/Orbit.ScriptExport.ANativeLens|native-actor:Orbit.Bindings.ACameraActor";
        if (new ScriptSurface(typeof(ANativeLens)).Schema !=
                BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape))) ||
            panel.NativeActorHeader != "Engine/StaticMeshActor.h" || panel.ManagedBase != null ||
            panel.NativeObjectHeader != null || child.NativeActorHeader != null || child.NativeObjectHeader != null ||
            child.ManagedBase != typeof(ANativePanel) || child.InheritedPropertyCount != 1 ||
            child.InheritedFunctionCount != 1 || child.InheritedComponentCount != 1 ||
            child.Functions[0].DeclaringType != typeof(ANativePanel) || header != Program.Generate(native.Reverse(), report: false))
            throw new InvalidDataException("Native Actor roots and managed descendants must have distinct, deterministic schemas.");

        string[] expected =
        [
            "#include \"Engine/StaticMeshActor.h\"", "#include \"Camera/CameraActor.h\"",
            "ANativeLens : public ACameraActor, public IOrbitManagedOwner",
            "ANativePanel : public AStaticMeshActor, public IOrbitManagedOwner",
            "ABrightPanel : public ANativePanel\n", "SetScriptType(TEXT(\"Orbit.ScriptExport.ABrightPanel\"));",
            "this->Marker->SetupAttachment(GetRootComponent());", "IOrbitManagedOwner::SetScriptTickGroup(TG_PrePhysics);",
            "int32 PulsePanel(int32 Value)", "return Super::ReadScriptValue(Slot, Out);",
            "return Super::TakeDamage(Amount, Event, InstigatorController, Causer);"
        ];
        foreach (string fragment in expected)
            if (!header.Contains(fragment))
                throw new InvalidDataException($"Missing native Actor binding '{fragment}'.");
        if (header.Split("ScriptBridge = IOrbitManagedOwner::CreateOrbitScriptBridge(*this, NAME_None);").Length != 3 ||
            header.Split("TObjectPtr<UOrbitScriptComponent> ScriptBridge;").Length != 3 ||
            header.Contains("AActor::SetRootComponent(") || header.Contains("IOrbitObjectBinding"))
            throw new InvalidDataException("Only the first managed Actor may create the bridge and it must preserve the UE root.");

        Reject("RootName requires", typeof(ARenamedLens));
        Reject("Root requires", typeof(AReplacedPanel));
        Reject("duplicate UE member", typeof(AComponentCollision));
        Reject("duplicate UE member", typeof(ANativePanel), typeof(AInheritedCollision));
        Reject("DefaultPawn requires", typeof(AWrongCameraPawn));
        Console.WriteLine("PASS  native camera and static mesh Actor roots, inherited bridges, schema and dynamic consumers.");
    }
}

[UClass] public class ANativeLens : ACameraActor { }
[UClass] public sealed class ACameraConsumer : AActor { [UFunction] public void SelectCamera(ANativeLens? lens) { } }
[UClass, ActorDefaults(Tags = new[] { "Test.Panel" }, TickGroup = ScriptTickGroup.PrePhysics)]
public class ANativePanel : AStaticMeshActor
{
    [UProperty(1)] public int Brightness { get; private set; }
    [DefaultComponent] public USceneComponent Marker { get; private set; } = null!;
    [UFunction] public virtual int PulsePanel(int value) => value + Brightness;
}
[UClass] public sealed class ABrightPanel : ANativePanel
{
    [UProperty(3)] public int Gain { get; private set; }
    public override int PulsePanel(int value) => base.PulsePanel(value * Gain);
    public override float TakeDamage(float damage) => base.TakeDamage(damage);
}
[UClass, ActorDefaults(RootName = "Lens")] public sealed class ARenamedLens : ACameraActor { }
[UClass] public sealed class AReplacedPanel : AStaticMeshActor
{
    [DefaultComponent(Root = true)] public USceneComponent Pivot { get; private set; } = null!;
}
[UClass] public sealed class AComponentCollision : ACameraActor
{
    [DefaultComponent] public USceneComponent CameraComponent { get; private set; } = null!;
}
[UClass] public sealed class AInheritedCollision : ANativePanel
{
    [DefaultComponent] public USceneComponent StaticMeshComponent0 { get; private set; } = null!;
}
[UClass(DefaultPawn = true)] public sealed class AWrongCameraPawn : ACameraActor { }
#endif
