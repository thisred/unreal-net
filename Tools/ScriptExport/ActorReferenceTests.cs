#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport
{
    internal static partial class SurfaceTests
    {
        private static void VerifyTypedActorReferences()
        {
            Type[] scripts = [typeof(ARefTarget), typeof(ARefBase), typeof(ARefChild), typeof(ARefHub),
                typeof(URefCatalog), typeof(ActorReferenceScript), typeof(ARefCall), typeof(ARefNested)];
            string header = Program.Generate(scripts, report: false);
            var hub = new ScriptSurface(typeof(ARefHub));
            const string shape = "orbit-actor-v2/Orbit.ScriptExport.ARefCall|Callable:frame:void:Connect(value:ARefTarget*|object:Orbit.ScriptExport.ARefTarget:Link;)";
            if (new ScriptSurface(typeof(ARefCall)).Schema != BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape))) ||
                !hub.ObjectReferences.SetEquals([typeof(ARefBase), typeof(ARefChild), typeof(ARefTarget)]) ||
                hub.Properties.Single(p => p.Name == "Leader").ManagedObjectType != typeof(ARefBase) ||
                header != Program.Generate(scripts.Reverse(), report: false))
                throw new InvalidDataException("Actor references must preserve the complete managed route and native type.");

            string[] expected =
            [
                "class ARefBase;\nclass ARefChild;\nclass ARefHub;\nclass ARefTarget;",
                "TObjectPtr<ARefBase> Leader = nullptr;", "TObjectPtr<ARefHub> Hub = nullptr;",
                "TArray<TObjectPtr<ARefChild>> Squad;", "TSet<TObjectPtr<ARefBase>> Seen;",
                "TMap<FString,TObjectPtr<ARefTarget>> ByName;", "TObjectPtr<ARefTarget> Unit = nullptr;",
                "TArray<FRefRecord> Members;",
                "ARefBase* Exchange(ARefTarget* Source, UPARAM(ref) ARefChild*& Current, ARefBase*& Previous);",
                "virtual ARefBase* Exchange_Implementation(ARefTarget* Source, ARefChild*& Current, ARefBase*& Previous)",
                "ARefTarget* Search(ARefBase* Value);",
                "DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOrbitRefHub_Updated, ARefBase*, Value)",
                "ARefChild* orbitOut1 = {};", "ARefBase* orbitOut2 = {};", "ARefBase* orbitResult = {};",
                "TArray<ARefChild*> Resolve(const TMap<int32,ARefBase*>& Inputs, TSet<ARefChild*>& Others)",
                "orbitFrame.PutContainer(0,", "orbitFrame.GetContainer(16,", "this->Updated.Broadcast(orbitArg0)"
            ];
            foreach (var fragment in expected)
                if (!header.Contains(fragment))
                    throw new InvalidDataException($"Missing typed Actor declaration or transfer '{fragment}'.");
            foreach (var name in new[] { "Leader", "Hub", "Selected", "Tracked" })
                if (!header.Contains($"FOrbitScriptBuffer::TransferTypedObject(FOrbitScriptBuffer::FindDeclaredProperty(StaticClass(), TEXT(\"{name}\")), &this->{name},"))
                    throw new InvalidDataException($"Missing typed Actor transfer for {name}.");

            // Check a simple Actor target in isolation, including one referenced only by a loose nested struct.
            foreach (var native in new Type[][] { scripts, [typeof(ARefCall), typeof(ARefTarget)],
                [typeof(ARefNested), typeof(ARefTarget)], [typeof(FRefGroup), typeof(ARefTarget)] })
            {
                Type[] mixed = [.. native, typeof(AEditorFields), typeof(FItemStack), typeof(EProbeMode)];
                var editor = new EditorSchema();
                Program.Generate(mixed, editor, report: false);
                using var manifest = JsonDocument.Parse(editor.Serialize(mixed));
                var actors = manifest.RootElement.GetProperty("actors");
                string hash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(Program.Generate(native, report: false))));
                if (actors.GetArrayLength() != 1 || actors[0].GetProperty("nativeName").GetString() != nameof(AEditorFields) ||
                    manifest.RootElement.GetProperty("staticHash").GetString() != hash)
                    throw new InvalidDataException("Typed Actor references or unrelated editor types crossed the native schema boundary.");
            }

            Reject("not included in this export", typeof(ARefCall), typeof(Other.ARefTarget));
            Reject("not included in this export", typeof(FRefGroup));
            Reject("Expected ARefTarget?", typeof(ANonNullActorField));
            Reject("nullable object reference", typeof(ANonNullActorCall));
            Reject("nullable object elements", typeof(ANonNullActorElements));
            Reject("Expected ARefTarget?", typeof(FNonNullActorRecord));
            Reject("Unsupported type", typeof(AUnmarkedActorReference));
            Console.WriteLine("PASS  typed Actor properties, frames, nested structures, target identity and editor dependencies.");
        }
    }

    [UClass] public sealed class ARefTarget : AActor { }
    [UClass] public abstract class ARefBase : ACharacter { }
    [UClass] public sealed class ARefChild : ARefBase
    {
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public ARefHub? Hub { get; set; }
    }
    [UClass] public sealed class ARefHub : AActor
    {
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public ARefBase? Leader { get; set; }
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public ARefChild?[] Squad { get; set; } = [];
        [GeneratedBinding, UProperty(VisibleInstanceOnly = true)] public HashSet<ARefBase?> Seen { get; set; } = [];
        [GeneratedBinding, UDelegate] public void Updated(ARefBase? value) { }
        [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)] public ARefTarget? Search(ARefBase? value) => null;
        [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
        public ARefBase? Exchange(ARefTarget? source, ref ARefChild? current, out ARefBase? previous) =>
            Exchange_Implementation(source, ref current, out previous);
        private ARefBase? Exchange_Implementation(ARefTarget? source, ref ARefChild? current, out ARefBase? previous) =>
            previous = current;
        [UFunction] public ARefChild?[] Resolve(Dictionary<int, ARefBase?> inputs, out HashSet<ARefChild?> others)
        {
            others = [];
            return [];
        }
    }
    [UClass] public sealed class URefCatalog : UObject
    {
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public ARefChild? Selected { get; set; }
    }
    [OrbitScript] public sealed class ActorReferenceScript : ActorScript<int>
    {
        [GeneratedBinding, UProperty(VisibleInstanceOnly = true)] public ARefTarget? Tracked { get; set; }
    }
    [UClass] public sealed class ARefCall : AActor { [UFunction] public void Connect(ARefTarget? link) { } }
    [UStruct] public struct FRefRecord
    {
        [UProperty] public ARefTarget? Unit { get; set; }
        [UProperty] public Dictionary<string, ARefTarget?> ByName { get; set; }
    }
    [UStruct] public struct FRefGroup { [UProperty] public FRefRecord[] Members { get; set; } }
    [UClass] public sealed class ARefNested : AActor { [UFunction] public FRefGroup Fetch() => default; }
    [UClass] public sealed class ANonNullActorField : AActor
    {
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public ARefTarget Tracked { get; set; } = null!;
    }
    [UClass] public sealed class ANonNullActorCall : AActor { [UFunction] public ARefTarget Fetch() => null!; }
    [UClass] public sealed class ANonNullActorElements : AActor { [UFunction] public void Set(ARefTarget[] items) { } }
    [UStruct] public struct FNonNullActorRecord { [UProperty] public ARefTarget Unit { get; set; } }
    [UClass] public sealed class AUnmarkedActorReference : AActor
    {
        [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public AUnmarkedActor? Tracked { get; set; }
    }
}

namespace Orbit.ScriptExport.Other
{
    [UClass] public sealed class ARefTarget : AActor { }
}
#endif
