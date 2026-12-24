#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Runtime.CompilerServices;
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyClassReferences()
    {
        Type[] scripts = [typeof(ARefTarget), typeof(ARefBase), typeof(URefLogicBase), typeof(URefMountBase),
            typeof(UEmptyProbe), typeof(ATypedClassPicker), typeof(UClassPickerObject), typeof(UClassPickerComponent)];
        VerifyDynamicReferences(scripts);
        VerifyReferenceGroups([.. scripts, typeof(ActorReferenceScript)], typeof(ARefTarget), typeof(ActorReferenceScript));
        string header = Program.Generate(scripts, report: false);
        foreach (var fragment in new[]
        {
            "TSubclassOf<AActor> AnyClass;", "TSubclassOf<ARefTarget> TargetClass;", "TSubclassOf<UEmptyProbe> AssetClass;",
            "TSubclassOf<URefMountBase> AnchorClass;", "TSubclassOf<APawn> PawnClass;",
            "TSubclassOf<UActorComponent> PartClass;", "TSubclassOf<USceneComponent> SceneClass;",
            "TSubclassOf<UObject> ObjectClass;", "TSubclassOf<APlayerController> ControllerClass;",
            "FOrbitScriptBuffer::Transfer(this->TargetClass, Kind, Data, Count, bWrite)",
            "FOrbitScriptBuffer::Transfer(this->AssetClass, Kind, Data, Count, bWrite)",
            "TSubclassOf<ATypedClassPicker> Choose(TSubclassOf<ARefBase> Source, UPARAM(ref) TSubclassOf<URefLogicBase>& Logic, TSubclassOf<ACharacter>& Hero)",
            "orbitFrame.Put(0, Source)", "orbitFrame.Get(1, orbitOut1)", "orbitFrame.Get(2, orbitOut2)",
            "TSubclassOf<ATypedClassPicker> orbitResult = {};", "TSubclassOf<ARefTarget> TransformClass_Implementation(",
            "return URefLogicBase::StaticClass();", "return ARefBase::StaticClass();"
        })
            if (!header.Contains(fragment)) throw new InvalidDataException($"Missing class reference declaration: {fragment}");
        using var document = JsonDocument.Parse(Manifest(scripts));
        var actor = document.RootElement.GetProperty("actors").EnumerateArray()
            .Single(item => item.GetProperty("nativeName").GetString() == nameof(ATypedClassPicker));
        if (actor.TryGetProperty("actorClasses", out _) || actor.TryGetProperty("structs", out _) ||
            actor.GetProperty("fields").EnumerateArray().Any(f => !f.GetProperty("live").GetBoolean() ||
                !f.GetProperty("kind").GetString()!.StartsWith("TSubclassOf<", StringComparison.Ordinal)) ||
            actor.GetProperty("functions")[0].GetProperty("result").GetString() != "TSubclassOf<ATypedClassPicker>" ||
            !new ScriptSurface(typeof(ATypedClassPicker)).ObjectReferences.SetEquals(
                [typeof(ARefTarget), typeof(ARefBase), typeof(URefMountBase), typeof(URefLogicBase), typeof(ATypedClassPicker)]))
            throw new InvalidDataException("Class selectors must describe their exact property and frame constraints.");
        Reject("not included in this export", [.. scripts.Where(t => t != typeof(URefLogicBase))]);
        Reject("Unsupported TSubclassOf target", typeof(ABadClassChoice));
        Reject("Unsupported Blueprint argument", typeof(AClassChoiceArray));
        Reject("Unsupported [UStruct] member", typeof(FClassChoiceField));
        Reject("Unsupported replicated property", typeof(AClassChoiceReplication));
        VerifyClassPackets();
        Console.WriteLine("PASS  TSubclassOf properties, typed events, dynamic and native dependencies, paths and component filters.");
    }

    private static void VerifyClassPackets()
    {
        static int Size<T>() where T : unmanaged => Unsafe.SizeOf<T>();
        var mesh = TSubclassOf<UActorComponent>.Of<UStaticMeshComponent>();
        var managed = TSubclassOf<UActorComponent>.Of<URefLogic>();
        var custom = TSubclassOf<AActor>.Of<ARefTarget>();
        if (Size<TSubclassOf<UActorComponent>>() != sizeof(int) || Size<TSubclassOf<AActor>>() != sizeof(int) ||
            mesh.Kind != ComponentTypes.Kind<UStaticMeshComponent>() || mesh.ManagedName != null ||
            mesh.Path != "/Script/Engine.StaticMeshComponent" || TSubclassOf<UActorComponent>.FromPath(mesh.Path) != mesh ||
            new ComponentFilter(managed).ManagedName != typeof(URefLogic).FullName || managed.IsNull ||
            custom.Path != $"managed:{typeof(ARefTarget).FullName}" || TSubclassOf<AActor>.Of<ARefTarget>() != custom ||
            TSubclassOf<AActor>.Of<APawn>().Path != "/Script/Engine.Pawn" ||
            TSubclassOf<UObject>.Of<UObject>().Path != "/Script/CoreUObject.Object" ||
            !default(TSubclassOf<UObject>).IsNull || default(TSubclassOf<UObject>).Path != "")
            throw new InvalidDataException("Component filter or unmanaged class identity changed.");
        var writer = new ScriptStructWriter();
        ScriptValue.PathCodec<TSubclassOf<AActor>>.Write(writer, custom);
        if (writer.Bytes[0] != 24 || writer.Bytes[1] != 1 ||
            BinaryPrimitives.ReadInt32LittleEndian(writer.Bytes[2..]) != custom.Path.Length ||
            Encoding.Unicode.GetString(writer.Bytes[6..]) != custom.Path)
            throw new InvalidDataException("Managed class route or UTF-16 class encoding changed.");
        foreach (var path in new[] { "", "/Script/Engine.Actor", "/Game/蓝图/BP_Unit.BP_Unit_C", "/Engine/Transient.UnrealNet_Gate_C" })
        {
            var value = TSubclassOf<AActor>.FromPath(path);
            writer = new ScriptStructWriter();
            ScriptValue.PathCodec<TSubclassOf<AActor>>.Write(writer, value);
            var reader = new ScriptStructReader(writer.Bytes, null!);
            if (ScriptValue.PathCodec<TSubclassOf<AActor>>.Read(ref reader) != value || value.IsNull != (path.Length == 0))
                throw new InvalidDataException("UE class path failed to round-trip.");
            reader.EnsureComplete();
        }
        foreach (var path in new[] { "managed:Unknown", "/Game/NoSuffix.NoSuffix", "/Script/.Actor", "/Bad/Name.Name_C",
            "/Game/A.A.C", "/Game/A.A:B_C", "/Game/A.\0_C", "/Script/Engine." + new string('a', 1024) })
        {
            try { TSubclassOf<AActor>.FromPath(path); }
            catch (ArgumentException) { continue; }
            throw new InvalidDataException($"Accepted invalid class path {path}.");
        }
    }
}

[UClass] public sealed class ATypedClassPicker : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TSubclassOf<AActor> AnyClass { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TSubclassOf<ARefTarget> TargetClass { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TSubclassOf<URefMountBase> AnchorClass { get; set; }
    [GeneratedBinding, UProperty(VisibleInstanceOnly = true)] public TSubclassOf<APawn> PawnClass { get; set; }
    [UFunction] public TSubclassOf<ATypedClassPicker> Choose(TSubclassOf<ARefBase> source, ref TSubclassOf<URefLogicBase> logic,
        out TSubclassOf<ACharacter> hero)
    {
        hero = default;
        return default;
    }
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public TSubclassOf<ARefTarget> TransformClass(TSubclassOf<AActor> candidate) => TransformClass_Implementation(candidate);
    private TSubclassOf<ARefTarget> TransformClass_Implementation(TSubclassOf<AActor> candidate) => TargetClass;
}

[UClass] public sealed class UClassPickerObject : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TSubclassOf<UEmptyProbe> AssetClass { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TSubclassOf<UObject> ObjectClass { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TSubclassOf<APlayerController> ControllerClass { get; set; }
}

[UClass] public sealed class UClassPickerComponent : UActorComponent
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TSubclassOf<UActorComponent> PartClass { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TSubclassOf<USceneComponent> SceneClass { get; set; }
}

[UClass] public sealed class ABadClassChoice : AActor { [UFunction] public TSubclassOf<string> GetBad() => default; }
[UClass] public sealed class AClassChoiceArray : AActor { [UFunction] public TSubclassOf<AActor>[] GetBad() => []; }
[UStruct] public struct FClassChoiceField { [UProperty] public TSubclassOf<AActor> Pick { get; set; } }
[UClass] public sealed class AClassChoiceReplication : AActor
{
    [GeneratedBinding, UProperty(Replicated = true)] public TSubclassOf<AActor> Pick { get; set; }
}
#endif
