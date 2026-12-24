#if !ORBIT_STANDALONE
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;
using TagCodec = Orbit.Bindings.ScriptContainers.Structure<Orbit.Bindings.FGameplayTag, Orbit.Bindings.ScriptText.GameplayTag>;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyNativeText()
    {
        Type[] scripts = [typeof(ATextProbe)];
        var editor = new EditorSchema();
        string header = Program.Generate(scripts, editor, report: false);
        foreach (string expected in new[]
        {
            "#include \"GameplayTagContainer.h\"", "FName LabelKey = NAME_None;", "FText Label = FText::GetEmpty();",
            "FGameplayTag State = FGameplayTag();", "TArray<FName> Keys;", "TArray<FText> Lines;", "TArray<FGameplayTag> States;",
            "TMap<FGameplayTag,FText> Messages;", "TMap<FName,FGameplayTag> Lookup;", "TSet<FGameplayTag> Active;",
            "TSet<FName> Seen;", "FOrbitScriptBuffer::Transfer(this->Label, Kind, Data, Count, bWrite)",
            "FOrbitScriptBuffer::Transfer(this->States, Kind, Data, Count, bWrite)",
            "FOrbitScriptBuffer::TransferContainer(FOrbitScriptBuffer::FindDeclaredProperty(StaticClass(), TEXT(\"Keys\"))",
            "FText FormatLabel(FName Key, const FText& Caption, UPARAM(ref) FGameplayTag& Status, TArray<FText>& Options)",
            "FText orbitResult = FText::GetEmpty();", "orbitFrame.Put(0, Key)", "orbitFrame.Put(1, Caption)",
            "orbitFrame.Get(2, orbitOut2)", "orbitFrame.GetContainer(3,", "const TArray<FGameplayTag>& TagsIn"
        })
            if (!header.Contains(expected))
                throw new InvalidDataException($"Missing native text or gameplay tag binding: {expected}");
        if (Program.Generate([typeof(ATextOnly)], report: false).Contains("GameplayTagContainer.h") ||
            !Program.Generate([typeof(ATagOnly)], report: false).Contains("GameplayTagContainer.h") ||
            !Program.Generate([typeof(FTextSample)], report: false).Contains("GameplayTagContainer.h"))
            throw new InvalidDataException("Gameplay tags need their native declaration only in headers that use them.");
        using var document = JsonDocument.Parse(editor.Serialize(scripts));
        var actor = document.RootElement.GetProperty("actors")[0];
        var structs = actor.GetProperty("structs");
        var fields = actor.GetProperty("fields").EnumerateArray().ToDictionary(
            f => f.GetProperty("name").GetString()!, f => f.GetProperty("kind").GetString());
        if (structs.GetArrayLength() != 1 || structs[0].GetProperty("name").GetString() != nameof(FTextSample) ||
            fields["LabelKey"] != "FName" || fields["Label"] != "FText" || fields["State"] != "FGameplayTag" ||
            fields["Keys"] != "TArray<FName>" || fields["Lines"] != "TArray<FText>" || fields["States"] != "TArray<FGameplayTag>" ||
            fields["Lookup"] != "TMap<FName,FGameplayTag>" || fields["Active"] != "TSet<FGameplayTag>")
            throw new InvalidDataException("Unexpected native text, tag or struct dependencies in the editor manifest.");
        Reject("Unsupported Blueprint argument", typeof(ATextKey));
        Reject("Unsupported Blueprint argument", typeof(ATextSet));
        Reject("non-null collection", typeof(ANullableNames));
        Reject("Unsupported replicated property", typeof(ATextReplication));
        VerifyTextPackets();
        Console.WriteLine("PASS  native names, localized text, gameplay tags, typed containers, frames and strict UTF-16 packets.");
    }

    private static void VerifyTextPackets()
    {
        var key = new FName("角色🚀_2");
        var tag = new FGameplayTag("Status.Playing");
        const string history = "NSLOCTEXT(\"Game\", \"Score\", \"Score\")";
        var localized = new FText("得分⭐", history);
        var translated = new FText("Score", history);
        var other = new FText("得分⭐", "NSLOCTEXT(\"Game\", \"Points\", \"Points\")");
        if (!FName.None.IsNone || FName.None.ToString() != "None" || !new FName("NoNe").IsNone ||
            !new FName("").IsNone || !new FName("_0").IsNone || !new FName("_2147483646").IsNone ||
            new FName("_01").IsNone || new FName("_2147483647").IsNone || new FName("None_0").IsNone ||
            new FName("A") != new FName("a") || new FName("É") == new FName("é") ||
            new HashSet<FName> { new("Cat"), new("CAT") }.Count != 1 || FGameplayTag.Empty != default ||
            tag != new FGameplayTag("STATUS.playing") || !new FGameplayTag("None").IsEmpty ||
            localized != translated || localized.GetHashCode() != translated.GetHashCode() ||
            localized == other || !localized.HasSameDisplayString(other) || localized.HasSameDisplayString(translated) ||
            localized == new FText(localized.DisplayString) || new FText(history).HasHistory || new FText("") != FText.Empty ||
            new FText("", "\"\"") != FText.Empty || new FText("Test", "\"Test\"") != new FText("Test") ||
            new FText("Test", "\"Test\"").GetHashCode() != new FText("Test").GetHashCode())
            throw new InvalidDataException("UE name folding or localized text identity was lost.");

        var writer = new ScriptStructWriter();
        writer.WriteLiteral<FName, ScriptText.Name>(key);
        writer.WriteLiteral<FText, ScriptText.Text>(localized);
        writer.WriteStruct<FGameplayTag, ScriptText.GameplayTag>(tag);
        using var stream = new MemoryStream();
        using var expected = new BinaryWriter(stream);
        void Text(string value)
        {
            expected.Write((byte)1);
            expected.Write(value.Length);
            expected.Write(Encoding.Unicode.GetBytes(value));
        }
        expected.Write((byte)21);
        Text(key.ToString());
        expected.Write((byte)22);
        Text(localized.DisplayString);
        Text(history);
        expected.Write((byte)10);
        expected.Write((byte)23);
        Text(tag.ToString());
        if (!writer.Bytes.SequenceEqual(stream.ToArray())) throw new InvalidDataException("Incorrect UE text wire format.");
        var reader = new ScriptStructReader(writer.Bytes, null!);
        if (reader.ReadLiteral<FName, ScriptText.Name>() != key || reader.ReadLiteral<FText, ScriptText.Text>() != localized ||
            reader.ReadStruct<FGameplayTag, ScriptText.GameplayTag>() != tag)
            throw new InvalidDataException("UE text packet did not round-trip.");
        reader.EnsureComplete();

        writer = new ScriptStructWriter();
        writer.WriteStructArray<FGameplayTag, ScriptText.GameplayTag>([tag, default]);
        writer.WriteContainer<FText[], ScriptContainers.References<FText, ScriptText.Text>>([new FText(history), localized]);
        writer.WriteContainer<Dictionary<FGameplayTag, FText>, ScriptContainers.Map<FGameplayTag, FText, TagCodec, ScriptText.Text>>(
            new() { [tag] = localized });
        writer.WriteContainer<FName[], ScriptContainers.References<FName, ScriptText.Name>>([default, default]);
        reader = new ScriptStructReader(writer.Bytes, null!);
        if (!reader.ReadStructArray<FGameplayTag, ScriptText.GameplayTag>().SequenceEqual([tag, default]) ||
            !reader.ReadContainer<FText[], ScriptContainers.References<FText, ScriptText.Text>>().SequenceEqual([new FText(history), localized]) ||
            reader.ReadContainer<Dictionary<FGameplayTag, FText>, ScriptContainers.Map<FGameplayTag, FText, TagCodec, ScriptText.Text>>()[tag] != localized ||
            !reader.ReadContainer<FName[], ScriptContainers.References<FName, ScriptText.Name>>().SequenceEqual([default, default]))
            throw new InvalidDataException("UE text collections failed to round-trip.");
        reader.EnsureComplete();

        static void Invalid(Action action)
        {
            try { action(); }
            catch (Exception ex) when (ex is InvalidDataException or ArgumentException) { return; }
            throw new InvalidDataException("Accepted invalid UE text.");
        }
        Invalid(() => new FName(new string('n', 1024)));
        Invalid(() => new FName("x\0y"));
        Invalid(() => new FText("\uD800"));
        Invalid(() => new FGameplayTag("Status.\0Done"));
        Invalid(() => ScriptText.Text.Write(new(), new FText(new string('x', 32768))));
        Invalid(() => ReadName([21, 1, 1, 0, 0, 0, 0, 0xD8]));
        Invalid(() => ReadName([21, 1, 2, 0, 0, 0, 1, 0]));
        Invalid(() => ReadName([23, 1, 0, 0, 0, 0]));
        static void ReadName(byte[] bytes)
        {
            var input = new ScriptStructReader(bytes, null!);
            ScriptText.Name.Read(ref input);
        }
    }
}

[UStruct]
public struct FTextSample
{
    [UProperty] public FName Identifier { get; set; }
    [UProperty] public FText Title { get; set; }
    [UProperty] public FText[] Lines { get; set; }
    [UProperty] public Dictionary<FGameplayTag, FText> Messages { get; set; }
}

[UClass]
public sealed class ATextProbe : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FName LabelKey { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FText Label { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FGameplayTag State { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FName[] Keys { get; set; } = [];
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FText[] Lines { get; set; } = [];
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FGameplayTag[] States { get; set; } = [];
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public Dictionary<FName, FGameplayTag> Lookup { get; set; } = [];
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public HashSet<FGameplayTag> Active { get; set; } = [];
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public HashSet<FName> Seen { get; set; } = [];
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FTextSample Sample { get; set; }
    [UFunction] public FText FormatLabel(FName key, FText caption, ref FGameplayTag status, out FText[] options)
    {
        options = Lines;
        return caption;
    }
    [UFunction] public FGameplayTag[] ListTags(FGameplayTag[] tagsIn) => tagsIn;
}

[UClass] public sealed class ATextOnly : AActor { [UFunction] public FText Translate(FName key) => default; }
[UClass] public sealed class ATagOnly : AActor { [UFunction] public FGameplayTag First(FGameplayTag[] list) => list[0]; }
[UClass] public sealed class ATextKey : AActor { [UFunction] public Dictionary<FText, int> Titles() => []; }
[UClass] public sealed class ATextSet : AActor { [UFunction] public HashSet<FText> Titles() => []; }
[UClass] public sealed class ANullableNames : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FName[]? Names { get; set; }
}
[UClass] public sealed class ATextReplication : AActor
{
    [GeneratedBinding, UProperty(Replicated = true)] public FText Title { get; set; }
}
#endif
