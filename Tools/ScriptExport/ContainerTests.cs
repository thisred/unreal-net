#if !ORBIT_STANDALONE
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyTypedContainers()
    {
        Type[] scripts = [typeof(ACollectionProbe)];
        var editor = new EditorSchema();
        string header = Program.Generate(scripts, editor, report: false);
        string[] expected =
        [
            "TArray<FItemStack> Rewards;",
            "TMap<EProbeMode,FNestedArray> Bundles;",
            "TArray<TObjectPtr<UObject>> Assets;",
            "TSet<TObjectPtr<AActor>> Targets;",
            "TMap<FString,TObjectPtr<UObject>> Textures;",
            "FOrbitScriptBuffer::TransferContainer(FOrbitScriptBuffer::FindDeclaredProperty(StaticClass(), TEXT(\"Bundles\")), &this->Bundles",
            "TSet<UObject*> Exchange(const TMap<int32,UObject*>& Values, UPARAM(ref) TMap<EProbeMode,AActor*>& Owners, TSet<FString>& Names);",
            "TArray<AActor*> Lookup(const TMap<FString,FItemStack>& Entries);",
            "StaticClass()->FindFunctionByName(TEXT(\"Exchange\"), EIncludeSuperFlag::ExcludeSuper)",
            "orbitFrame.PutContainer(0, FindFProperty<FProperty>(orbitFunction, TEXT(\"Values\")), &Values)",
            "orbitFrame.GetContainer(16, orbitFunction->GetReturnProperty(), &orbitResult)",
            "Frame.GetContainer(1, FindFProperty<FProperty>(orbitFunction, TEXT(\"Owners\")), &orbitArg1)",
            "Frame.PutContainer(2, FindFProperty<FProperty>(orbitFunction, TEXT(\"Names\")), &orbitArg2)",
            "Frame.PutContainer(16, orbitFunction->GetReturnProperty(), &orbitResult)"
        ];
        foreach (string fragment in expected)
        {
            if (!header.Contains(fragment, StringComparison.Ordinal))
            {
                throw new InvalidDataException($"Missing generated UE container binding: {fragment}.");
            }
        }

        using var document = JsonDocument.Parse(editor.Serialize(scripts));
        var actor = document.RootElement.GetProperty("actors")[0];
        var fields = actor.GetProperty("fields").EnumerateArray().Select(p => p.GetProperty("kind").GetString());
        var structs = actor.GetProperty("structs").EnumerateArray().Select(p => p.GetProperty("name").GetString());
        if (!fields.SequenceEqual(["TArray<TObjectPtr<UObject>>", "TMap<EProbeMode,FNestedArray>", "TSet<TObjectPtr<AActor>>",
                "TMap<FString,TObjectPtr<UObject>>"]) || !structs.SequenceEqual(["FItemStack", "FNestedArray"]) ||
            actor.GetProperty("enums")[0].GetProperty("name").GetString() != "EProbeMode" ||
            actor.GetProperty("functions")[0].GetProperty("result").GetString() != "TSet<UObject*>" ||
            actor.GetProperty("functions")[1].GetProperty("result").GetString() != "TArray<AActor*>")
        {
            throw new InvalidDataException("Invalid typed UE container dependencies or native names.");
        }
        Reject("acyclic", typeof(FRecursiveArray));
        Reject("acyclic", typeof(FRecursiveMap));
        Reject("nullable object elements", typeof(ARequiredObjectList));
        Reject("Unsupported Blueprint argument", typeof(ANestedContainers));
        Reject("Wrap typed containers", typeof(ACollectionDelegate));
        VerifyElementRoutes();
        VerifyFStringKeys();
        VerifyWriterLifetime();
        Console.WriteLine("PASS  typed UE container properties, frames, object pointers and recursive dependency checks.");
    }

    private static void VerifyElementRoutes()
    {
        string header = Program.Generate([typeof(ACollectionProbe), typeof(ANestedReward), typeof(AStackList)], report: false);
        VerifyRoutes(header, "if (Kind == 15) return FOrbitScriptBuffer::TransferElement(",
            ["Assets", "Bundles", "Targets", "Textures", "Costs", "Inventory", "Items"]);
        VerifyRoutes(header, "if (Kind == 16) return FOrbitScriptBuffer::TransferNestedElement(",
            ["Bundle", "Bundles", "Items"]);
    }

    private static void VerifyRoutes(string header, string route, string[] properties)
    {
        if (header.Split(route).Length != properties.Length + 1)
        {
            throw new InvalidDataException($"Unexpected number of element routes for {route}.");
        }
        foreach (string name in properties)
        {
            string field = $"FOrbitScriptBuffer::FindDeclaredProperty(StaticClass(), TEXT(\"{name}\")), &this->{name}, Data, Count, bWrite);";
            if (!header.Contains(route + field, StringComparison.Ordinal))
            {
                throw new InvalidDataException($"Missing single-element transfer on {name}.");
            }
        }
    }

    private static void VerifyFStringKeys()
    {
        ScriptContainers.Set<string, ScriptContainers.Text>.Write(new ScriptStructWriter(), ["é", "É", "a"]);
        var prices = new Dictionary<string, int> { ["éItem"] = 1, ["ÉItem"] = 2 };
        ScriptContainers.Map<string, int, ScriptContainers.Text, ScriptContainers.Integer>.Write(new ScriptStructWriter(), prices);
        prices.Add("éITEM", 3);
        RejectDuplicateKeys(() => ScriptContainers.Map<string, int, ScriptContainers.Text, ScriptContainers.Integer>
            .Write(new ScriptStructWriter(), prices));
        var names = new HashSet<string>(StringComparer.Ordinal) { "Epic", "EPIC" };
        RejectDuplicateKeys(() => ScriptContainers.Set<string, ScriptContainers.Text>.Write(new ScriptStructWriter(), names));
        var labels = new Dictionary<string, int>(ReferenceEqualityComparer.Instance)
        {
            [new string('x', 2)] = 1,
            [new string('x', 2)] = 2
        };
        RejectDuplicateKeys(() => ScriptContainers.Map<string, int, ScriptContainers.Text, ScriptContainers.Integer>
            .Write(new ScriptStructWriter(), labels));
    }

    private static void RejectDuplicateKeys(Action write)
    {
        try
        {
            write();
        }
        catch (ArgumentException error) when (error.ParamName == "value")
        {
            return;
        }
        throw new InvalidDataException("Expected duplicate UE keys to fail before calling native code.");
    }

    private sealed class InterruptedWrite(ScriptStructWriter writer) : Exception
    {
        internal ScriptStructWriter Writer { get; } = writer;
    }

    private readonly struct ThrowingCodec : IScriptStructCodec<FItemStack>
    {
        public static FItemStack Read(ref ScriptStructReader reader)
        {
            throw new NotSupportedException();
        }

        public static void Write(ScriptStructWriter writer, FItemStack value)
        {
            writer.WriteInt32(42);
            throw new InterruptedWrite(writer);
        }
    }

    private readonly struct ThrowingElement : IScriptElement<int>
    {
        public static int Read(ref ScriptStructReader reader)
        {
            throw new NotSupportedException();
        }

        public static void Write(ScriptStructWriter writer, int value)
        {
            writer.WriteInt32(value);
            throw new InterruptedWrite(writer);
        }
    }

    private sealed record WriterProbe(ScriptStructWriter Retained, bool Nested = false);

    private sealed class ProbeComplete : Exception
    {
    }

    private readonly struct ReentrantCodec : IScriptElement<WriterProbe>
    {
        public static bool SupportsWriterReuse
        {
            get { return true; }
        }

        public static WriterProbe Read(ref ScriptStructReader reader)
        {
            throw new NotSupportedException();
        }

        public static void Write(ScriptStructWriter writer, WriterProbe probe)
        {
            VerifyReleased(probe.Retained);
            writer.WriteInt32(1);
            if (!probe.Nested)
            {
                RunWriterProbe(probe with { Nested = true });
                writer.WriteInt32(2);
                VerifyReleased(probe.Retained);
            }
            // Stop before default(ScriptValue) crosses into the native host.
            throw new ProbeComplete();
        }
    }

    private static void RunWriterProbe(WriterProbe probe)
    {
        try
        {
            default(ScriptValue).WriteContainer<WriterProbe, ReentrantCodec>(probe);
        }
        catch (ProbeComplete)
        {
            return;
        }
        throw new InvalidDataException("The nested writer probe did not complete.");
    }

    private static void VerifyReleased(ScriptStructWriter writer)
    {
        try
        {
            writer.WriteInt32(8);
        }
        catch (ObjectDisposedException)
        {
            return;
        }
        throw new InvalidDataException("A codec retained access to a returned UE buffer.");
    }

    private static void VerifyRetainedWriter(Action write)
    {
        try
        {
            write();
        }
        catch (InterruptedWrite error)
        {
            VerifyReleased(error.Writer);
            var probe = new WriterProbe(error.Writer);
            RunWriterProbe(probe);
            RunWriterProbe(probe);
            VerifyReleased(error.Writer);
            return;
        }
        throw new InvalidDataException("The custom codec did not interrupt the write.");
    }

    private static void VerifyWriterLifetime()
    {
        var owned = new ScriptStructWriter();
        owned.WriteString(new string('x', 100));
        VerifyRetainedWriter(() => default(ScriptValue).WriteStructArray<FItemStack, ThrowingCodec>([default]));
        VerifyRetainedWriter(() =>
            default(ScriptValue).WriteContainer<HashSet<int>, ScriptContainers.Set<int, ThrowingElement>>([42]));
        owned.WriteInt32(7);
    }
}

[UClass]
public sealed class ACollectionProbe : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public UObject?[] Assets { get; set; } = [];

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public Dictionary<EProbeMode, FNestedArray> Bundles { get; set; } = [];

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public HashSet<AActor?> Targets { get; set; } = [];

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public Dictionary<string, UObject?> Textures { get; set; } = [];

    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public HashSet<UObject?> Exchange(Dictionary<int, UObject?> values, ref Dictionary<EProbeMode, AActor?> owners, out HashSet<string> names)
    {
        return Exchange_Implementation(values, ref owners, out names);
    }

    private HashSet<UObject?> Exchange_Implementation(Dictionary<int, UObject?> values, ref Dictionary<EProbeMode, AActor?> owners, out HashSet<string> names)
    {
        names = [];
        return [.. values.Values];
    }

    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)]
    public AActor?[] Lookup(Dictionary<string, FItemStack> entries)
    {
        return [];
    }
}

[UStruct]
public struct FRecursiveArray
{
    [UProperty] public FRecursiveArray[] Children { get; set; }
}

[UStruct]
public struct FRecursiveMap
{
    [UProperty] public Dictionary<int, FRecursiveMap> Children { get; set; }
}

[UClass]
public sealed class ARequiredObjectList : AActor
{
    [UFunction]
    public void Assign(UObject[] items)
    {
    }
}

[UClass]
public sealed class ANestedContainers : AActor
{
    [UFunction]
    public void Assign(Dictionary<int, HashSet<int>> items)
    {
    }
}

[UClass]
public sealed class ACollectionDelegate : AActor
{
    [UDelegate, GeneratedBinding]
    public void Changed(HashSet<string> items)
    {
    }
}
#endif
