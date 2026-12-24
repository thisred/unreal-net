#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport
{
    internal static partial class SurfaceTests
    {
        private static void VerifyTypedComponentReferences()
        {
            Type[] scripts = [typeof(URefLogicBase), typeof(URefLogic), typeof(URefMountBase), typeof(URefMount),
                typeof(ARefComponentHub), typeof(ARefComponentCall), typeof(ARefComponentField), typeof(ARefComponentGroup),
                typeof(URefComponentCatalog), typeof(ComponentReferenceScript)];
            string header = Program.Generate(scripts, report: false);
            var hub = new ScriptSurface(typeof(ARefComponentHub));
            // UE uses the U prefix for all three kinds of reference. The wire schema must distinguish them.
            static void CheckShape(Type owner, string members)
            {
                string shape = $"orbit-actor-v2/{owner.FullName}{members}";
                ulong expected = BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape)));
                if (new ScriptSurface(owner).Schema != expected)
                    throw new InvalidDataException($"Lost the component reference kind in {owner.Name}.");
            }
            CheckShape(typeof(ARefComponentCall),
                "|Callable:frame:void:Connect(value:URefLogicBase*|component:Orbit.ScriptExport.URefLogicBase:Link;)");
            CheckShape(typeof(ARefComponentField),
                "|live:TObjectPtr<URefMountBase>:ActiveMount=nullptr|scene-component:Orbit.ScriptExport.URefMountBase");
            if (header != Program.Generate(scripts.Reverse(), report: false) ||
                !hub.ObjectReferences.SetEquals([typeof(URefLogicBase), typeof(URefLogic), typeof(URefMountBase), typeof(URefMount)]) ||
                hub.Properties.Single(p => p.Name == "SelectedMount").ManagedObjectType != typeof(URefMountBase) ||
                hub.Properties.Single(p => p.Name == "LegacyAnchor") is not { NativeType: "FOrbitComponentReference", Live: false, ManagedObjectType: null } ||
                hub.Components.Single() is not { Name: "DefaultMount", IsManaged: true, IsScene: true })
                throw new InvalidDataException("A live component reference, selector, or default subobject lost its distinct binding.");

            string[] expected =
            [
                "class URefLogic;\nclass URefLogicBase;\nclass URefMount;\nclass URefMountBase;",
                "TObjectPtr<URefMountBase> SelectedMount = nullptr;",
                "FOrbitComponentReference LegacyAnchor;", "return ReadReference(LegacyAnchor, Out);",
                "this->DefaultMount = CreateDefaultSubobject<URefMount>(TEXT(\"DefaultMount\"));",
                $"case {hub.Properties.Count}: return this->ReadDefaultComponent(this->DefaultMount.Get(), Out);",
                "TArray<TObjectPtr<URefLogic>> Receivers;", "TSet<TObjectPtr<URefMountBase>> Anchors;",
                "TMap<FString,TObjectPtr<URefLogicBase>> ByTag;", "TObjectPtr<URefMountBase> Socket = nullptr;",
                "TArray<FComponentLink> Links;",
                "URefMountBase* Exchange(URefLogicBase* Source, UPARAM(ref) URefMount*& Current, URefLogic*& Previous);",
                "virtual URefMountBase* Exchange_Implementation(URefLogicBase* Source, URefMount*& Current, URefLogic*& Previous)",
                "URefLogic* Locate(URefMountBase* Target);",
                "DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOrbitRefComponentHub_Observed, URefLogic*, Logic, URefMountBase*, Socket)",
                "URefMount* orbitOut1 = {};", "URefLogic* orbitOut2 = {};", "URefMountBase* orbitResult = {};",
                "TArray<URefMount*> Gather(const TMap<int32,URefLogicBase*>& Inputs, TSet<URefMount*>& Others)",
                "orbitFrame.PutContainer(0,", "orbitFrame.GetContainer(16,", "this->Observed.Broadcast(orbitArg0, orbitArg1)"
            ];
            foreach (string fragment in expected)
                if (!header.Contains(fragment)) throw new InvalidDataException($"Missing typed component binding '{fragment}'.");
            foreach (var name in new[] { "SelectedMount", "Partner", "Driver", "Tracked", "SelectedLogic" })
                if (!header.Contains($"FOrbitScriptBuffer::TransferTypedObject(FOrbitScriptBuffer::FindDeclaredProperty(StaticClass(), TEXT(\"{name}\")), &this->{name},"))
                    throw new InvalidDataException($"Missing reflected component transfer for {name}.");

            VerifyDynamicReferences(typeof(ARefComponentCall), typeof(URefLogicBase));
            VerifyDynamicReferences(typeof(ARefComponentField), typeof(URefMountBase));
            VerifyDynamicReferences(typeof(ARefComponentGroup), typeof(URefLogicBase), typeof(URefMountBase));
            VerifyUnusedStruct(typeof(FComponentLinkGroup), typeof(URefLogicBase), typeof(URefMountBase));
            VerifyReferenceGroups(scripts, typeof(URefLogicBase), typeof(URefLogic), typeof(URefMountBase), typeof(URefMount),
                typeof(ARefComponentHub), typeof(ComponentReferenceScript));
            Reject("Referenced managed component", typeof(ARefComponentCall), typeof(Other.URefLogicBase));
            Reject("not included in this export", typeof(FComponentLinkGroup), typeof(URefMountBase));
            Reject("Expected URefMountBase?", typeof(ARequiredComponentField));
            Reject("Expected URefLogicBase?", typeof(FRequiredComponentLink));
            Reject("nullable object reference", typeof(ARequiredComponentCall));
            Reject("nullable object elements", typeof(ARequiredComponentElements));
            Reject("Unsupported type", typeof(AUnmarkedComponentField));
            Reject("Unsupported type", typeof(ASnapshotComponentField));
            Reject("Unsupported Blueprint argument", typeof(ARawComponentCall));
            Reject("generated public partial", typeof(ALiveSceneSelector));
            Console.WriteLine("PASS  typed component pins, fields, collections, cyclic links, native dependencies and selector compatibility.");
        }
    }

    [UClass] public abstract class URefLogicBase : UActorComponent { }
    [UClass] public sealed class URefLogic : URefLogicBase
    {
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public URefMount? Partner { get; set; }
    }
    [UClass] public abstract class URefMountBase : USceneComponent { }
    [UClass] public sealed class URefMount : URefMountBase
    {
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public URefLogic? Driver { get; set; }
    }
    [UClass] public sealed class ARefComponentHub : AActor
    {
        [DefaultComponent] public URefMount DefaultMount { get; private set; } = null!;
        [UProperty] public USceneComponent? LegacyAnchor { get; private set; }
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public URefMountBase? SelectedMount { get; set; }
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public URefLogic?[] Receivers { get; set; } = [];
        [GeneratedBinding, UProperty(VisibleInstanceOnly = true)] public HashSet<URefMountBase?> Anchors { get; set; } = [];
        [GeneratedBinding, UDelegate] public void Observed(URefLogic? logic, URefMountBase? socket) { }
        [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)] public URefLogic? Locate(URefMountBase? target) => null;
        [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
        public URefMountBase? Exchange(URefLogicBase? source, ref URefMount? current, out URefLogic? previous) =>
            Exchange_Implementation(source, ref current, out previous);
        private URefMountBase? Exchange_Implementation(URefLogicBase? source, ref URefMount? current, out URefLogic? previous)
        {
            previous = source as URefLogic;
            return current;
        }
        [UFunction] public URefMount?[] Gather(Dictionary<int, URefLogicBase?> inputs, out HashSet<URefMount?> others)
        {
            others = [];
            return [];
        }
    }
    [UClass] public sealed class URefComponentCatalog : UObject
    {
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public URefLogic? SelectedLogic { get; set; }
    }
    [OrbitScript] public sealed class ComponentReferenceScript : ActorScript<int>
    {
        [GeneratedBinding, UProperty(VisibleInstanceOnly = true)] public URefMount? Tracked { get; set; }
    }
    [UClass] public sealed class ARefComponentCall : AActor { [UFunction] public void Connect(URefLogicBase? link) { } }
    [UClass] public sealed class ARefComponentField : AActor
    {
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public URefMountBase? ActiveMount { get; set; }
    }
    [UStruct] public struct FComponentLink
    {
        [UProperty] public URefMountBase? Socket { get; set; }
        [UProperty] public Dictionary<string, URefLogicBase?> ByTag { get; set; }
    }
    [UStruct] public struct FComponentLinkGroup { [UProperty] public FComponentLink[] Links { get; set; } }
    [UClass] public sealed class ARefComponentGroup : AActor { [UFunction] public FComponentLinkGroup Fetch() => default; }
    [UClass] public sealed class ARequiredComponentField : AActor
    {
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public URefMountBase ActiveMount { get; set; } = null!;
    }
    [UStruct] public struct FRequiredComponentLink { [UProperty] public URefLogicBase Logic { get; set; } }
    [UClass] public sealed class ARequiredComponentCall : AActor { [UFunction] public void Inspect(URefLogic logic) { } }
    [UClass] public sealed class ARequiredComponentElements : AActor { [UFunction] public void Set(URefMount[] items) { } }
    [UClass] public sealed class AUnmarkedComponentField : AActor
    {
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UUnmarkedComponent? TargetPart { get; set; }
    }
    [UClass] public sealed class ASnapshotComponentField : AActor { [UProperty] public URefMount? Anchor { get; private set; } }
    [UClass] public sealed class ARawComponentCall : AActor { [UFunction] public void Inspect(USceneComponent? scene) { } }
    [UClass] public sealed class ALiveSceneSelector : AActor
    {
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public USceneComponent? Selector { get; set; }
    }
}

namespace Orbit.ScriptExport.Other
{
    [UClass] public abstract class URefLogicBase : UActorComponent { }
}
#endif
