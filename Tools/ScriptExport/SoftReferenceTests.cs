#if !ORBIT_STANDALONE
using System.Buffers.Binary;
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifySoftReferences()
    {
        Type[] scripts = [typeof(ASoftPicker), typeof(ARefTarget), typeof(ARefBase), typeof(UEmptyProbe),
            typeof(URefLogicBase), typeof(URefMountBase)];
        VerifyDynamicReferences(scripts);
        VerifyReferenceGroups([.. scripts, typeof(ActorReferenceScript)], typeof(ARefTarget), typeof(ActorReferenceScript));
        string header = Program.Generate(scripts, report: false);
        foreach (var fragment in new[]
        {
            "#include \"UObject/SoftObjectPtr.h\"", "#include \"Engine/StaticMesh.h\"", "#include \"Engine/DataTable.h\"",
            "#include \"Engine/Texture2D.h\"", "TSoftObjectPtr<UStaticMesh> Model;", "TSoftClassPtr<ARefBase> HeroClass;",
            "TSoftObjectPtr<ARefTarget> Enemy;", "TSoftObjectPtr<URefLogicBase> LogicAsset;", "TSoftClassPtr<UEmptyProbe> ScriptClass;",
            "FOrbitScriptBuffer::Transfer(this->Enemy, Kind, Data, Count, bWrite)",
            "FOrbitScriptBuffer::Transfer(this->HeroClass, Kind, Data, Count, bWrite)",
            "TSoftObjectPtr<UTexture2D> GetPreview(const TSoftObjectPtr<AActor>& Unit, UPARAM(ref) TSoftClassPtr<URefMountBase>& Mount, TSoftObjectPtr<UDataTable>& Rules)",
            "TSoftClassPtr<ASoftPicker> PickSoft_Implementation(const TSoftClassPtr<AActor>& Choice)",
            "orbitFrame.Put(0, Unit)", "orbitFrame.Get(1, orbitOut1)", "orbitFrame.Get(2, orbitOut2)"
        })
            if (!header.Contains(fragment)) throw new InvalidDataException($"Missing soft reference binding: {fragment}");
        using var document = JsonDocument.Parse(Manifest(scripts));
        var actor = document.RootElement.GetProperty("actors").EnumerateArray()
            .Single(item => item.GetProperty("nativeName").GetString() == nameof(ASoftPicker));
        if (actor.TryGetProperty("structs", out _) || actor.TryGetProperty("actorClasses", out _) ||
            actor.GetProperty("fields").EnumerateArray().Any(f =>
                !f.GetProperty("kind").GetString()!.StartsWith("TSoft", StringComparison.Ordinal)) ||
            actor.GetProperty("functions")[0].GetProperty("result").GetString() != "TSoftObjectPtr<UTexture2D>" ||
            !new ScriptSurface(typeof(ASoftPicker)).ObjectReferences.SetEquals(scripts))
            throw new InvalidDataException("Soft references lost their class constraints or introduced asset dependencies.");

        foreach (var type in new[] { typeof(UDataAsset), typeof(UPrimaryDataAsset), typeof(UDataTable), typeof(UPhysicalMaterial),
            typeof(UStaticMesh), typeof(UTexture), typeof(UTexture2D), typeof(UMaterialInterface), typeof(UMaterial), typeof(USoundBase) })
            if (ScriptSurface.NativeType(typeof(TSoftObjectPtr<>).MakeGenericType(type)) != $"TSoftObjectPtr<{type.Name}>" ||
                ScriptSurface.NativeType(typeof(TSoftClassPtr<>).MakeGenericType(type)) != $"TSoftClassPtr<{type.Name}>")
                throw new InvalidDataException($"Missing soft reference binding for {type}.");
        Reject("Unsupported TSoftClassPtr target", typeof(ABadSoftTarget));
        Reject("Unsupported Blueprint argument", typeof(ASoftArray));
        Reject("Unsupported [UStruct] member", typeof(FSoftField));
        Reject("Unsupported replicated property", typeof(ASoftReplicated));
        VerifySoftPackets();
        Console.WriteLine("PASS  typed soft class and object references, unmounted paths, subobjects and strict packet bounds.");
    }

    private static void VerifySoftPackets()
    {
        static void RoundTrip<T>(T value, byte kind) where T : struct, IScriptPath<T>, IEquatable<T>
        {
            var writer = new ScriptStructWriter();
            ScriptValue.PathCodec<T>.Write(writer, value);
            if (writer.Bytes[0] != kind || writer.Bytes[1] != 1 ||
                BinaryPrimitives.ReadInt32LittleEndian(writer.Bytes[2..]) != value.Path.Length ||
                Encoding.Unicode.GetString(writer.Bytes[6..]) != value.Path)
                throw new InvalidDataException($"Unexpected soft path encoding: {value.Path}.");
            var reader = new ScriptStructReader(writer.Bytes, null!);
            if (!ScriptValue.PathCodec<T>.Read(ref reader).Equals(value))
                throw new InvalidDataException($"Soft path did not round-trip: {value.Path}.");
            reader.EnsureComplete();
        }

        RoundTrip(default(TSoftObjectPtr<UObject>), 25);
        RoundTrip(default(TSoftClassPtr<AActor>), 26);
        RoundTrip(TSoftObjectPtr<UStaticMesh>.FromPath("/Engine/BasicShapes/Cube.Cube"), 25);
        RoundTrip(TSoftObjectPtr<AActor>.FromPath("/OptionalDLC/地图/关卡.关卡:PersistentLevel.Actor_3"), 25);
        RoundTrip(TSoftClassPtr<AActor>.FromPath("/Script/Engine.Pawn"), 26);
        RoundTrip(TSoftClassPtr<ARefTarget>.FromPath("/OptionalDLC/BP_Unit.BP_Unit_C"), 26);
        RoundTrip(TSoftObjectPtr<UObject>.FromPath("/A/" + new string('p', 1002) + "." + new string('n', 1023)), 25);
        if (!TSoftClassPtr<AActor>.FromPath("").IsNull || !default(TSoftObjectPtr<UStaticMesh>).IsNull ||
            TSoftObjectPtr<UObject>.FromPath("/Game/Test.Test") != TSoftObjectPtr<UObject>.FromPath("/Game/Test.TEST"))
            throw new InvalidDataException("Unexpected UE soft reference equality or null state.");

        static void Invalid(Action action)
        {
            try { action(); }
            catch (Exception error) when (error is InvalidDataException or ArgumentException) { return; }
            throw new InvalidDataException("Accepted invalid soft path.");
        }
        foreach (string path in new[] { "A.A", "/Game/Test", "/Game/Test.", "/Game/Test.Object:Sub:Inner",
            "/Game/Test.A..B", "/Game/Test.Test:", "/Game/Test.Test:Actor.", "/Game/Test.Test:None", "/Game/A._1",
            "/A//B.B", "/Game/Te st.Test", "/Game/A.X\0Y", "/Game/A.\u0080", "/Game/A.\uD800", "/Game/A.X?Y",
            "/A/" + new string('p', 1003) + ".Name", "/A/B." + new string('n', 1024), "/A/B.C:" + new string('s', 1024) })
            Invalid(() => TSoftObjectPtr<UObject>.FromPath(path));
        Invalid(() => TSoftClassPtr<AActor>.FromPath("/Game/Test.Test"));
        Invalid(() => TSoftClassPtr<AActor>.FromPath("/Game/Test.Test:Sub_C"));
        Invalid(() => TSoftClassPtr<AActor>.FromPath("managed:Game.AClass"));
    }
}

[UClass] public sealed class ASoftPicker : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TSoftObjectPtr<UStaticMesh> Model { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TSoftObjectPtr<ARefTarget> Enemy { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TSoftObjectPtr<URefLogicBase> LogicAsset { get; set; }
    [GeneratedBinding, UProperty(VisibleInstanceOnly = true)] public TSoftClassPtr<ARefBase> HeroClass { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public TSoftClassPtr<UEmptyProbe> ScriptClass { get; set; }
    [UFunction] public TSoftObjectPtr<UTexture2D> GetPreview(TSoftObjectPtr<AActor> unit,
        ref TSoftClassPtr<URefMountBase> mount, out TSoftObjectPtr<UDataTable> rules)
    {
        rules = default;
        return default;
    }
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public TSoftClassPtr<ASoftPicker> PickSoft(TSoftClassPtr<AActor> choice) => PickSoft_Implementation(choice);
    private TSoftClassPtr<ASoftPicker> PickSoft_Implementation(TSoftClassPtr<AActor> choice) => default;
}

[UClass] public sealed class ABadSoftTarget : AActor { [UFunction] public TSoftClassPtr<string> GetBad() => default; }
[UClass] public sealed class ASoftArray : AActor { [UFunction] public TSoftObjectPtr<UObject>[] GetBad() => []; }
[UStruct] public struct FSoftField { [UProperty] public TSoftClassPtr<AActor> Pick { get; set; } }
[UClass] public sealed class ASoftReplicated : AActor
{
    [GeneratedBinding, UProperty(Replicated = true)] public TSoftObjectPtr<UStaticMesh> Pick { get; set; }
}
#endif
