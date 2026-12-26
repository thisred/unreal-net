using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    internal static void Run()
    {
        string bootstrap = Program.Generate([]);
        if (!bootstrap.Contains("OrbitScriptTypes.generated.h") || !bootstrap.Contains("AOrbitPlayerGameMode : public AGameModeBase") ||
            !bootstrap.Contains("""OrbitNative::ConfigurePlayerDefaults(*this, TEXT(""), TEXT(""), ErrorMessage);""") ||
            !bootstrap.Contains("inline UClass* OrbitFindManagedActorClass(") ||
            !bootstrap.Contains("inline UClass* OrbitFindManagedObjectClass(") ||
            !bootstrap.Contains("#define ORBIT_HAS_MANAGED_REFERENCE_CLASSES 1\n\ninline UClass* OrbitFindManagedReferenceClass(") ||
            bootstrap.Contains("#if WITH_EDITOR\n#define ORBIT_HAS_MANAGED_REFERENCE_CLASSES") ||
            !bootstrap.Contains("OrbitFindManagedActorClass(ManagedType)") ||
            !bootstrap.Contains("OrbitFindManagedObjectClass(ManagedType)") ||
            bootstrap.Contains("OrbitFindManagedComponentClass(ManagedType)"))
        {
            throw new InvalidDataException("An empty project needs class resolvers and the configurable game mode.");
        }
        string header = Program.Generate([typeof(ProbeScript), typeof(AProbeActor), typeof(EmptyScript)]);
        if (header != Program.Generate([typeof(EmptyScript), typeof(ProbeScript), typeof(AProbeActor)]) ||
            !header.Contains("#include \"OrbitScriptTypes.generated.h\"") ||
            !header.Contains("UOrbitEmptyScriptComponent") ||
            !header.Contains("float Factor = 1.25f;") ||
            !header.Contains("int32 Add(int32 Points)") ||
            !header.Contains("return CallScriptFunction(0, Points);") ||
            !header.Contains("return CallScriptFunction(1, 0);"))
        {
            throw new InvalidDataException("Unstable or unexpected script component output.");
        }

        if (!header.Contains("UCLASS(Blueprintable, BlueprintType)\nclass ORBITBRIDGE_API AProbeActor : public AOrbitManagedActor") ||
            !header.Contains("SetScriptType(TEXT(\"Orbit.ScriptExport.AProbeActor\"));") ||
            !header.Contains("int32 Strength = 42;") ||
            !header.Contains("int32 Strike(int32 Damage)") ||
            !header.Contains("return CallScriptFunction(0, Damage);") ||
            !header.Contains("return AProbeActor::StaticClass();") ||
            header.Contains("return UOrbitProbeScriptComponent::StaticClass();"))
        {
            throw new InvalidDataException("Expected a Blueprintable Actor with its own properties, functions and class lookup.");
        }

        Reject("mismatched default", typeof(WrongDefaultScript));
        Reject("mismatched default", typeof(ANonFiniteDouble));
        Reject("readable and writable", typeof(ReadOnlyScript));
        Reject("Unsupported Blueprint argument", typeof(WrongSignatureScript));
        Reject("Invalid Blueprint parameter", typeof(ReservedParameterScript));
        Reject("duplicate UE member", typeof(DuplicateMemberScript));
        Reject("Duplicate generated UE class", typeof(ProbeScript), typeof(ProbeScript));
        Reject("Duplicate generated UE class", typeof(ProbeScript), typeof(AOrbitProbeScriptComponent));
        Reject("Missing [OrbitScript]", typeof(UnmarkedScript));
        Reject("Missing [UClass]", typeof(AUnmarkedActor));
        Reject("A-prefixed", typeof(MissingPrefix));
        Reject("A-prefixed", typeof(AWrongBase));
        Reject("duplicate UE member", typeof(AReservedMember));
        VerifyEvents();
        VerifyBufferAndDelegateExports();
        VerifyEnumLayout();
        VerifyFunctionFrames();
        VerifyDoubles();
        VerifyEditorFunctions();
        VerifyEditorComponents();
        VerifyPropertyMetadata();
        VerifyFormerNames();
        VerifyStructProperties();
        VerifyMathStructs();
        VerifyNativeText();
        VerifyClassReferences();
        VerifyInterfaces();
        VerifySoftReferences();
        VerifyWeakReferences();
        VerifyNativeObjectBases();
        VerifySubsystems();
        VerifyWorldIsolation();
        VerifyWidgetBindings();
        VerifyDataAssetsAndTables();
        VerifyDefaultComponents();
        VerifyBoundComponents();
        VerifyManagedComponents();
        VerifyPlayerClasses();
        VerifyNativeActorBases();
        VerifyGameFramework();
        VerifyNetworking();
        VerifyActorDefaults();
        VerifyScenePreview();
        VerifyManagedObjects();
        VerifyManagedObjectFunctions();
        VerifyEditorObjects();
        VerifyEditorInheritance();
        VerifyEditorIndex();
        VerifyEditorReferences();
        VerifyEditorStructReferences();
        VerifyTypedObjectProperties();
        VerifyTypedObjectCalls();
        VerifyTypedActorReferences();
        VerifyTypedComponentReferences();
        VerifyObjectInheritance();
        VerifyModuleExport();
        Console.WriteLine("PASS  deterministic Actor and component export, invalid properties, signatures, duplicates and missing markers.");
    }

    private static void VerifyManagedObjects()
    {
        Type[] native = [typeof(UInventoryProbe), typeof(UEmptyProbe)];
        var surface = new ScriptSurface(native[0]);
        string header = Program.Generate(native, report: false);
        if (!surface.IsObject || surface.IsActor || surface.Schema == 0 || surface.LiveSlots.Count != 8 ||
            surface.Properties.Any(field => !field.Live) ||
            !surface.Properties.Select(field => field.Property.Name).SequenceEqual(
                ["Ally", "Count", "Data", "Label", "Linked", "Offset", "Scale", "Write"]) ||
            surface.Properties.Where((field, slot) => surface.LiveSlots[field.Property.Name] != slot).Any() ||
            header != Program.Generate(native.Reverse(), report: false) ||
            !header.Contains("#include \"OrbitManagedObject.h\"") ||
            !header.Contains("class ORBITBRIDGE_API UInventoryProbe : public UOrbitManagedObject") ||
            !header.Contains("virtual const TCHAR* OrbitManagedType() const override { return TEXT(\"Orbit.ScriptExport.UInventoryProbe\"); }") ||
            header.Contains("ScriptType =") || !header.Contains($"case -1: Out = 0x{surface.Schema:X16}ULL;") ||
            !header.Contains("UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly,") ||
            !header.Contains("int32 Count = 3;") || !header.Contains("TObjectPtr<AActor> Ally = nullptr;") ||
            !header.Contains("TObjectPtr<UObject> Linked = nullptr;") || !header.Contains("FString Label;") ||
            !header.Contains("FVector Offset = FVector::ZeroVector;") || !header.Contains("TArray<int32> Data;") ||
            !header.Contains("float Scale = 1.25f;") || !header.Contains("bool bWrite = true;") ||
            !header.Contains("case 1: Out = static_cast<uint32>(this->Count);") ||
            !header.Contains("case 6: FMemory::Memcpy(&this->Scale, &Bits, sizeof(Bits));") ||
            !header.Contains("case 7: this->bWrite = Bits != 0;") ||
            !header.Contains("FOrbitScriptBuffer::Transfer(this->Data, Kind, InData, InCount, InbWrite)"))
            throw new InvalidDataException("Incorrect native UObject properties, slot order or value accessors.");

        var editor = new EditorSchema();
        Type[] scripts = [.. native, typeof(AEditorFields)];
        string mixed = Program.Generate(scripts, editor, report: false);
        string[] lookups = mixed.Split("inline UClass* OrbitFindManagedObjectClass(");
        using var manifest = JsonDocument.Parse(editor.Serialize(scripts));
        string nativeHeader = Program.Generate([], report: false);
        if (lookups.Length != 2 || lookups[0].Contains("return UInventoryProbe::StaticClass();") ||
            !lookups[0].Contains("return AEditorFields::StaticClass();") || lookups[1].Contains("AEditorFields") ||
            !lookups[1].Contains("return UEmptyProbe::StaticClass();") || !lookups[1].Contains("return UInventoryProbe::StaticClass();") ||
            manifest.RootElement.GetProperty("actors").GetArrayLength() != 1 ||
            !manifest.RootElement.GetProperty("objects").EnumerateArray().Select(o => o.GetProperty("nativeName").GetString())
                .SequenceEqual([nameof(UEmptyProbe), nameof(UInventoryProbe)]) ||
            manifest.RootElement.GetProperty("staticHash").GetString() != Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(nativeHeader))))
            throw new InvalidDataException("UObject instance-only fields must preserve the dynamic class layout.");

        Reject("Missing [UClass]", Program.SelectScripts([typeof(UUnmarkedProbe)]));
        Reject("U-prefixed", typeof(BadObjectName));
        Reject("not included in this export", typeof(UChildProbe));
        Reject("default constructor", typeof(UPrivateProbe));
        Reject("Actor settings", typeof(UPlayerProbe));
        Reject("Actor settings", typeof(UActorDefaultsProbe));
        Reject("[DefaultComponent]", typeof(UObjectComponentProbe));
        Reject("[EditorPreview]", typeof(UPreviewObjectProbe));
        Reject("BlueprintReadWrite or VisibleInstanceOnly", typeof(USnapshotProbe));
        Reject("generated public partial", typeof(UAutomaticProbe));
        Reject("must define a zero value", typeof(UBadEnumProbe));
        Reject("AActor?", typeof(UNonNullableActorProbe));
        Reject("duplicate UE member", typeof(UReservedProbe));
        Reject("Duplicate generated UE class", typeof(UOrbitManagedObject));
        Reject("Duplicate generated UE class", typeof(UTexture2d));
        Reject("Duplicate generated UE class", typeof(AProbeActor), typeof(UProbeActor));
        Reject("Duplicate generated UE struct", typeof(FItemStack), typeof(UItemStack));
        Console.WriteLine("PASS  managed UObject discovery, static schema, typed native slots, class lookup and declaration diagnostics.");
    }

    private static void VerifyManagedObjectFunctions()
    {
        Type[] scripts = [typeof(UCallableProbe), typeof(UObjectEventsProbe)];
        var editor = new EditorSchema();
        string header = Program.Generate(scripts, editor, report: false);
        var calls = new ScriptSurface(typeof(UCallableProbe));
        const string shape = "orbit-object-v1/Orbit.ScriptExport.UCallableProbe|Callable:Int32:Activate(Amount)";
        if (calls.Schema != System.Buffers.Binary.BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape))) ||
            !header.Contains("UCLASS(Blueprintable, BlueprintType)\nclass ORBITBRIDGE_API UCallableProbe : public UOrbitManagedObject") ||
            !header.Contains("UFUNCTION(BlueprintCallable, Category = \"Orbit|UCallableProbe\")\n    int32 Activate(int32 Amount)") ||
            !header.Contains("return CallScriptFunction(0, Amount);"))
            throw new InvalidDataException("Expected a Blueprintable UObject with a callable scalar method in its schema.");

        var events = new ScriptSurface(typeof(UObjectEventsProbe));
        using var manifest = JsonDocument.Parse(editor.Serialize(scripts));
        var objects = manifest.RootElement.GetProperty("objects");
        if (!events.Functions.Select(m => m.Name).SequenceEqual(["Apply", "Changed", "Evaluate", "Finished", "Inspect", "Notify", "Preview"]) ||
            !events.EventSlots.Values.SequenceEqual([0, 1, 2, 3, 5, 6]) || events.Functions.Count(ScriptSurface.UsesFrame) != 4 ||
            header != Program.Generate(scripts.Reverse(), report: false) ||
            manifest.RootElement.GetProperty("actors").GetArrayLength() != 0 ||
            objects.GetArrayLength() != 2 || objects[0].GetProperty("nativeName").GetString() != nameof(UCallableProbe) ||
            !objects[1].GetProperty("functions").EnumerateArray().Select(f => f.GetProperty("name").GetString()).SequenceEqual(events.Functions.Select(f => f.Name)) ||
            manifest.RootElement.GetProperty("staticHash").GetString() != Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(Program.Generate([], report: false)))))
            throw new InvalidDataException("Editor UObject events must have the same function slots as the native header.");

        string[] expected =
        [
            "virtual int32 Apply_Implementation(int32 Delta)",
            "InvokeScriptEvent(int32 InSlot, int32 InArgument, int32& InOut) override",
            "case 0: InOut = Apply(InArgument); return 0;",
            "DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOrbitObjectEventsProbe_Changed, const FString&, Reason, UObject*, Source);",
            "UPROPERTY(BlueprintAssignable, Category = \"Orbit|UObjectEventsProbe\")",
            "InvokeScriptFrame(int32 InSlot, FOrbitCallFrame& InFrame) override",
            "InFrame.Get(1, orbitArg1)", "this->Changed.Broadcast(orbitArg0, orbitArg1);",
            "FString Evaluate(const FString& Text, UPARAM(ref) int32& Points, UObject*& Item);",
            "virtual FString Evaluate_Implementation(const FString& Text, int32& Points, UObject*& Item)",
            "CallScriptFrame(2, orbitFrame)", "InFrame.Put(1, orbitArg1)", "InFrame.Put(2, orbitArg2)", "InFrame.Put(16, orbitResult)",
            "case 3: InOut = 0; this->Finished.Broadcast(InArgument); return 0;",
            "enum class EProbeMode : uint8", "bool Inspect(EProbeMode Mode)", "CallScriptFrame(4, orbitFrame)",
            "case 5: InOut = 0; Notify(); return 0;", "FItemStack Preview();", "this->Preview();"
        ];
        foreach (string fragment in expected)
            if (!header.Contains(fragment, StringComparison.Ordinal))
                throw new InvalidDataException($"Missing generated UObject binding '{fragment}'.");

        Reject("partial methods", typeof(UDelegateProbe));
        Reject("Missing or invalid", typeof(UInvalidNativeProbe));
        Reject("parameter direction", typeof(UInvalidSignalProbe));
        Reject("duplicate UE member", typeof(UReservedDispatchProbe));
        Reject("duplicate UE member", typeof(UOverloadedProbe));
        Reject("Invalid Blueprint signature", typeof(UOptionalProbe));
        Reject("Invalid Blueprint parameter", typeof(UShadowProbe));
        Console.WriteLine("PASS  UObject method and event slots, multicast delegates, native defaults, frame types and declaration diagnostics.");
    }

    private static void VerifyTypedObjectProperties()
    {
        Type[] scripts = [typeof(USecondLink), typeof(ALinkOwner), typeof(LinkScript), typeof(UFirstLink)];
        string header = Program.Generate(scripts, report: false);
        var surface = new ScriptSurface(typeof(ALinkOwner));
        const string shape = "orbit-actor-v2/Orbit.ScriptExport.ALinkOwner|live:TObjectPtr<UFirstLink>:Head=nullptr|object:Orbit.ScriptExport.UFirstLink";
        if (surface.Schema != System.Buffers.Binary.BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape))) ||
            surface.Properties.Single().ManagedObjectType != typeof(UFirstLink) ||
            header != Program.Generate(scripts.Reverse(), report: false) ||
            !header.Contains("class UFirstLink;\nclass USecondLink;\n\nUCLASS(") ||
            !header.Contains("TObjectPtr<UFirstLink> Head = nullptr;") ||
            !header.Contains("TObjectPtr<USecondLink> Next = nullptr;") ||
            !header.Contains("TObjectPtr<UFirstLink> Previous = nullptr;") ||
            !header.Contains("TObjectPtr<UFirstLink> Self = nullptr;") ||
            !header.Contains("TObjectPtr<USecondLink> Tail = nullptr;"))
            throw new InvalidDataException("Incorrect forward declarations, typed UObject references or schema.");
        foreach (string field in new[] { "Head", "Next", "Previous", "Self", "Tail" })
        {
            if (!header.Contains($"FOrbitScriptBuffer::TransferTypedObject(FOrbitScriptBuffer::FindDeclaredProperty(StaticClass(), TEXT(\"{field}\")), &this->{field}, Kind, Data, Count, bWrite)"))
                throw new InvalidDataException($"Missing reflected UObject transfer for {field}.");
        }
        VerifyReferenceGroups(scripts, typeof(LinkScript), typeof(UFirstLink), typeof(USecondLink));

        Reject("not included in this export", typeof(ALinkOwner));
        Reject("not included in this export", typeof(UFirstLink));
        Reject("Expected UFirstLink?", typeof(ANonNullLink));
        Reject("generated public partial", typeof(APrivateLink));
        Reject("generated public partial", typeof(AAutomaticLink));
        Reject("Unsupported type", typeof(AAssetLink));
        Reject("Unsupported type", typeof(AUnmarkedLink));
        Console.WriteLine("PASS  typed UObject references on Actors, script components and objects, cycles, schema and invalid targets.");
    }

    private static void VerifyTypedObjectCalls()
    {
        Type[] scripts = [typeof(ALinkFunction), typeof(ALinkArray), typeof(ALinkBundleOwner), typeof(ULinkDirectory),
            typeof(UFirstLink), typeof(USecondLink)];
        string header = Program.Generate(scripts, report: false);
        const string shape = "orbit-actor-v2/Orbit.ScriptExport.ALinkFunction|Callable:frame:void:Connect(value:UFirstLink*|object:Orbit.ScriptExport.UFirstLink:Link;)";
        if (new ScriptSurface(typeof(ALinkFunction)).Schema !=
            System.Buffers.Binary.BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape))) ||
            header != Program.Generate(scripts.Reverse(), report: false) ||
            !header.Contains("void Connect(UFirstLink* Link)") ||
            !header.Contains("UFirstLink* Swap(UFirstLink* Item, UPARAM(ref) USecondLink*& Other, UFirstLink*& Previous)") ||
            !header.Contains("DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOrbitLinkDirectory_Updated, UFirstLink*, Value)") ||
            !header.Contains("TArray<TObjectPtr<UFirstLink>> Links;") ||
            !header.Contains("TMap<FString,TObjectPtr<UFirstLink>> ByName;") ||
            !header.Contains("EProbeMode Mode = EProbeMode::Idle;") ||
            !header.Contains("TransferStruct(FLinkBundle::StaticStruct(), &this->Current,") ||
            !header.Contains("TransferStructArray(FLinkBundle::StaticStruct(), &this->Bundles,") ||
            !header.Contains("if (Kind == 15 || Kind == 16) return FOrbitScriptBuffer::TransferInstanceElement(FOrbitScriptBuffer::FindDeclaredProperty(StaticClass(), TEXT(\"Bundles\"))") ||
            !header.Contains("TSet<TObjectPtr<USecondLink>> Seen;") ||
            !header.Contains("TObjectPtr<UFirstLink> Primary = nullptr;") ||
            !header.Contains("TArray<UFirstLink*> Resolve(const TMap<int32,UFirstLink*>& Inputs, TSet<USecondLink*>& Others)") ||
            !header.Contains("TransferContainer(FOrbitScriptBuffer::FindDeclaredProperty(StaticClass(), TEXT(\"Links\"))"))
            throw new InvalidDataException("Managed object names, containers or frame directions were lost during export.");

        VerifyDynamicReferences(scripts);
        VerifyReferenceGroups([.. scripts, typeof(LinkScript)], typeof(LinkScript), typeof(UFirstLink), typeof(USecondLink));

        foreach (var owner in new[] { typeof(ALinkFunction), typeof(ALinkArray), typeof(FLinkBundle), typeof(ALinkBundleOwner) })
            Reject("not included in this export", owner);
        Reject("nullable object reference", typeof(ANonNullCall));
        Reject("nullable object elements", typeof(ANonNullElements));
        Reject("Unsupported Blueprint argument", typeof(AUnmarkedCall));
        Reject("Unsupported Blueprint argument", typeof(AObjectKey));
        Console.WriteLine("PASS  typed UObject function signatures, struct members, reference containers, export dependencies and schema.");
    }

    private static void VerifyDoubles()
    {
        Type[] types = [typeof(ADoubleSlots), typeof(UDoubleObject), typeof(ADoubleFunction)];
        VerifyNativeReferences(types);
        string header = Program.Generate(types, report: false);
        if (!header.Contains("double Progress = 0.0;") ||
            !header.Contains("double Threshold = 1.0000000000000002;") ||
            !header.Contains("FOrbitScriptBuffer::Transfer(this->Progress, Kind, Data, Count, bWrite)") ||
            !header.Contains("FOrbitScriptBuffer::Transfer(this->Intensity, Kind, Data, Count, bWrite)") ||
            !header.Contains("&Threshold, sizeof(double))") ||
            !header.Contains("double ScaleValue(double Input)") ||
            header.Contains("WriteScriptValue("))
            throw new InvalidDataException("Expected exact native double defaults, snapshot reads, transfer slots and calls.");
    }

    private static void VerifyNativeReferences(params Type[][] cases)
    {
        foreach (var native in cases)
        {
            Type[] mixed = [.. native, typeof(AEditorFields), typeof(FItemStack), typeof(EProbeMode)];
            var editor = new EditorSchema();
            Program.Generate(mixed, editor, report: false);
            using var manifest = JsonDocument.Parse(editor.Serialize(mixed));
            var actors = manifest.RootElement.GetProperty("actors");
            string hash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(Program.Generate(native, report: false))));
            if (manifest.RootElement.TryGetProperty("components", out _) || manifest.RootElement.TryGetProperty("objects", out _) ||
                actors.GetArrayLength() != 1 || actors[0].GetProperty("nativeName").GetString() != nameof(AEditorFields) ||
                manifest.RootElement.GetProperty("staticHash").GetString() != hash)
                throw new InvalidDataException($"Incorrect native editor dependencies for {native[0].FullName}.");
        }
    }

    private static void VerifyObjectInheritance()
    {
        Type[] scripts = [typeof(UChildProbe), typeof(UOpenProbe), typeof(UZBaseProbe)];
        VerifyDynamicReferences(scripts);
        string header = Program.Generate(scripts, report: false);
        var root = new ScriptSurface(typeof(UZBaseProbe));
        var parent = new ScriptSurface(typeof(UOpenProbe));
        var child = new ScriptSurface(typeof(UChildProbe));
        if (header != Program.Generate(scripts.Reverse(), report: false) ||
            !parent.ObjectReferences.Contains(typeof(UZBaseProbe)) ||
            root.ManagedBase != null || parent.ManagedBase != typeof(UZBaseProbe) || child.ManagedBase != typeof(UOpenProbe) ||
            child.InheritedPropertyCount != parent.Properties.Count || child.InheritedFunctionCount != parent.Functions.Count ||
            !child.Properties.Select(p => p.Name).SequenceEqual(["Weight", "Title", "Age", "Label"]) ||
            !child.Functions.Select(m => m.Name).SequenceEqual(["Notify", "Score", "Update", "Visit", "Activate", "Format"]) ||
            child.Functions[1].DeclaringType != typeof(UZBaseProbe) || child.Functions[3].DeclaringType != typeof(UOpenProbe) ||
            child.EventSlots["Notify"] != 0 || child.EventSlots["Update"] != 2 || child.EventSlots["Activate"] != 4 ||
            child.Schema == parent.Schema || parent.Schema == root.Schema)
            throw new InvalidDataException("Object inheritance changed inherited properties, callback slots or schema.");

        int first = header.IndexOf("UCLASS(Abstract, NotBlueprintable, BlueprintType)\nclass ORBITBRIDGE_API UZBaseProbe : public UOrbitManagedObject", StringComparison.Ordinal);
        int second = header.IndexOf("class ORBITBRIDGE_API UOpenProbe : public UZBaseProbe", StringComparison.Ordinal);
        int third = header.IndexOf("class ORBITBRIDGE_API UChildProbe : public UOpenProbe", StringComparison.Ordinal);
        string[] lookups = header.Split("inline UClass* OrbitFindManagedReferenceClass(");
        if (first < 0 || second <= first || third <= second ||
            lookups.Length != 2 || lookups[0].Contains("return UZBaseProbe::StaticClass();") ||
            !lookups[1].Contains("return UZBaseProbe::StaticClass();") || !lookups[0].Contains("return UChildProbe::StaticClass();") ||
            header.Split("int32 Score(int32 Points)").Length != 2 || header.Split("int32 Weight = 3;").Length != 2 ||
            header.Split("DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(").Length != 3 ||
            !header.Contains("FOrbitZBaseProbe_Notify Notify;") || !header.Contains("FOrbitOpenProbe_Update Update;"))
            throw new InvalidDataException("Incorrect UE class order, abstract class lookup or duplicate reflected declarations.");
        foreach (string call in new[] { "ReadScriptValue", "WriteScriptValue", "TransferScriptValue", "InvokeScriptEvent", "InvokeScriptFrame" })
            if (!header[third..].Contains($"default: return Super::{call}("))
                throw new InvalidDataException($"Missing inherited dispatch for {call}.");

        Reject("not included in this export", typeof(UOpenProbe));
        Reject("Missing [UClass]", typeof(UParentMissing));
        Reject("hides inherited", typeof(UHideProbe), typeof(UZBaseProbe), typeof(UOpenProbe));
        Reject("Do not repeat [UFunction]", typeof(URepeatProbe), typeof(UZBaseProbe), typeof(UOpenProbe));
        Console.WriteLine("PASS  abstract UObject parents, stable inherited slots, virtual calls and derived-only reflection.");
    }

    private static void VerifyModuleExport()
    {
        // The test assembly contains intentionally invalid scripts. Only export the valid probes.
        string game = typeof(Game.AMonster).Assembly.Location;
        string probes = typeof(APreviewProbe).Assembly.Location;
        Type[] Load(string first, string second)
        {
            var all = Program.LoadTypes([first, second]);
            var selected = all.Where(t => t.FullName == typeof(Game.AMonster).FullName ||
                t.FullName == typeof(APreviewProbe).FullName || t.FullName == typeof(UInventoryProbe).FullName).ToArray();
            return Program.SelectScripts(selected);
        }

        var scripts = Load(game, probes);
        string header = Program.Generate(scripts, report: false);
        if (scripts.Length != 3 || header != Program.Generate(Load(probes, game), report: false) ||
            !header.Contains("UInventoryProbe::StaticClass()") ||
            !header.Contains("AMonster::StaticClass()") || !header.Contains("APreviewProbe::StaticClass()") ||
            PreviewExport.Collect(scripts).Values.Single().Name != "Beacon")
            throw new InvalidDataException("Aggregated reflection and preview export lost a script or depended on DLL order.");

        static void RejectModule(Action run, string diagnostic)
        {
            try { run(); }
            catch (InvalidDataException error) when (error.Message.Contains(diagnostic, StringComparison.Ordinal)) { return; }
            throw new InvalidDataException($"Expected module diagnostic '{diagnostic}'.");
        }
        RejectModule(() => Program.LoadTypes([game, game]), "Duplicate or reserved assembly");
        RejectModule(() => Program.LoadTypes([game, typeof(AActor).Assembly.Location]), "Duplicate or reserved assembly");
        RejectModule(() => Program.SelectScripts([.. scripts, typeof(Game.AMonster)]), "Ambiguous managed script");
        RejectModule(() => Program.SelectScripts([.. scripts, typeof(UInventoryProbe)]), "Ambiguous managed script");
        Console.WriteLine("PASS  multi-assembly reflection, shared type identity, order independence and ambiguous routes.");
    }

    private static void VerifyEditorFunctions()
    {
        Type[] native = [];
        Type[] scripts = [typeof(Game.AMonster), typeof(AEditorCalls), typeof(AEditorFields), typeof(AEditorWithFrame),
            typeof(AEditorWithDelegate), typeof(AEditorWithArray), typeof(AEditorWithEnum), typeof(EProbeMode),
            typeof(AEditorWithObject)];
        var editor = new EditorSchema();
        Program.Generate(scripts, editor, report: false);
        string header = Program.Generate(native, report: false);
        string hash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(header)));
        using var document = JsonDocument.Parse(editor.Serialize(scripts));
        var layouts = document.RootElement.GetProperty("actors").EnumerateArray();
        var monster = layouts.Single(a => a.GetProperty("nativeName").GetString() == nameof(Game.AMonster));
        var actors = layouts.Where(a => a.GetProperty("nativeName").GetString() != nameof(Game.AMonster)).ToArray();
        if (!monster.GetProperty("managedDamage").GetBoolean() ||
            document.RootElement.GetProperty("staticHash").GetString() != hash || actors.Length != 7 ||
            actors[0].GetProperty("nativeName").GetString() != nameof(AEditorCalls) ||
            actors[2].GetProperty("functions")[0].GetProperty("result").GetString() != "TArray<int32>" ||
            actors[3].GetProperty("functions")[0].GetProperty("kind").GetString() != "Delegate" ||
            actors[3].GetProperty("functions")[0].GetProperty("parameters")[0].GetProperty("type").GetString() != "int32" ||
            actors[4].GetProperty("enums")[0].GetProperty("entries")[1].GetProperty("value").GetInt32() != 7 ||
            actors[4].GetProperty("functions")[0].GetProperty("parameters")[0].GetProperty("type").GetString() != "EProbeMode" ||
            actors[5].GetProperty("nativeName").GetString() != nameof(AEditorWithFrame) ||
            actors[6].GetProperty("functions")[0].GetProperty("parameters")[0].GetProperty("type").GetString() != "AActor*" ||
            actors[6].GetProperty("functions")[1].GetProperty("result").GetString() != "UObject*")
        {
            throw new InvalidDataException("Invalid dynamic object, enum, array or delegate description or native hash.");
        }

        const string scalar = """[{"name":"Apply","kind":"Callable","argument":"Points","returnsInt":true},""" +
            """{"name":"Notify","kind":"BlueprintImplementableEvent","argument":"Count","returnsInt":false},""" +
            """{"name":"Query","kind":"BlueprintNativeEvent","argument":"","returnsInt":true},""" +
            """{"name":"ResetScore","kind":"Callable","argument":"","returnsInt":false}]""";
        if (actors[0].GetProperty("functions").GetRawText() != scalar)
        {
            throw new InvalidDataException("Scalar functions must retain their previous editor manifest bytes.");
        }

        string schema = new ScriptSurface(typeof(AEditorFields)).Schema.ToString("X16");
        string legacy = $$"""{"managedName":"Orbit.ScriptExport.AEditorFields","nativeName":"AEditorFields","schema":"{{schema}}","fields":[{"name":"Points","kind":"int32","defaultValue":"42","live":false}]}""";
        if (actors[1].GetRawText() != legacy)
        {
            throw new InvalidDataException("Property-only Actors must retain their previous editor manifest bytes.");
        }
        VerifyEditorFrames(actors[5].GetProperty("functions"));
        Console.WriteLine("PASS  mixed editor function slots, native exclusions and previous manifest compatibility.");
    }

    private static void VerifyEditorFrames(JsonElement functions)
    {
        var methods = functions.EnumerateArray().Select(method =>
            (method.GetProperty("name").GetString(), method.GetProperty("kind").GetString(),
                method.TryGetProperty("result", out var result) ? result.GetString() : null));
        if (!methods.SequenceEqual([
            ("Add", "Callable", "int32"),
            ("CanContinue", "Callable", "bool"),
            ("Current", "BlueprintImplementableEvent", "FVector"),
            ("Describe", "BlueprintNativeEvent", "FString"),
            ("Increment", "Callable", null),
            ("Measure", "Callable", "float"),
            ("ResetValues", "Callable", "void")]) ||
            functions[0].GetProperty("parameters").GetArrayLength() != 2 ||
            functions[1].GetProperty("parameters")[0].GetProperty("direction").GetString() != "ref" ||
            functions[2].GetProperty("parameters").GetArrayLength() != 0 ||
            functions[4].GetProperty("argument").GetString() != "Count" ||
            functions[5].GetProperty("parameters").GetArrayLength() != 16 ||
            functions[6].GetProperty("parameters")[0].GetProperty("direction").GetString() != "out")
        {
            throw new InvalidDataException("Unexpected scalar/frame slot order, result or parameter list.");
        }

        var parameters = functions[3].GetProperty("parameters").EnumerateArray().Select(parameter =>
            (parameter.GetProperty("name").GetString(), parameter.GetProperty("type").GetString(),
                parameter.GetProperty("direction").GetString()));
        if (!parameters.SequenceEqual([
            ("Target", "FVector", "in"),
            ("Weight", "float", "in"),
            ("Active", "bool", "ref"),
            ("Message", "FString", "out"),
            ("Amount", "int32", "in")]))
        {
            throw new InvalidDataException("Editor function parameters must match the declared signature in order.");
        }
    }

    private static void VerifyBufferAndDelegateExports()
    {
        var surface = new ScriptSurface(typeof(ABufferProbe));
        string output = Program.Generate([typeof(ABufferProbe), typeof(EProbeMode)]);
        if (output != Program.Generate([typeof(ABufferProbe)]) ||
            !output.Contains("UENUM(BlueprintType)\nenum class EProbeMode : uint8\n{\n    Idle = 0,\n    Active = 7,") ||
            !output.Contains("FString Label;") || !output.Contains("FVector Waypoint = FVector::ZeroVector;") ||
            !output.Contains("TArray<int32> Loot;") || !output.Contains("TObjectPtr<AActor> Ally = nullptr;") ||
            !output.Contains("EProbeMode Mode = EProbeMode::Idle;") ||
            !output.Contains("DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOrbitBufferProbe_Changed, int32, Total);") ||
            !output.Contains("DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOrbitBufferProbe_Finished);") ||
            !output.Contains("UPROPERTY(BlueprintAssignable,") || output.Contains("UFUNCTION(") ||
            !output.Contains("this->Changed.Broadcast(Argument);") || !output.Contains("this->Finished.Broadcast();") ||
            surface.EventSlots.Count != 2 || surface.LiveSlots.Count != 5 || output.Contains("WriteScriptValue("))
        {
            throw new InvalidDataException("Unexpected property or multicast delegate output.");
        }
        foreach (var (property, slot) in surface.LiveSlots)
        {
            string route = $"case {slot}:\n";
            if (property == nameof(ABufferProbe.Loot))
            {
                route += "            if (Kind == 15) return FOrbitScriptBuffer::TransferElement(FOrbitScriptBuffer::FindDeclaredProperty(StaticClass(), TEXT(\"Loot\")), &this->Loot, Data, Count, bWrite);\n";
            }
            if (!output.Contains(route + $"            return FOrbitScriptBuffer::Transfer(this->{property}, Kind, Data, Count, bWrite);"))
            {
                throw new InvalidDataException($"Missing buffer route for {property}.");
            }
        }
        Reject("zero value", typeof(ENoZero));
        Reject("duplicate UE enum entry", typeof(EAlias));
        Reject("duplicate UE enum entry", typeof(EReserved));
        Reject("duplicate UE enum entry", typeof(EOverflow));
        Reject("duplicate UE enum entry", typeof(ECase));
        Reject("duplicate UE enum entry", typeof(EKeyword));
        Reject("E-prefixed", typeof(EReserved__Name));
        Reject("E-prefixed", typeof(WrongPrefix));
        Reject("byte storage", typeof(EInt32));
        Reject("public [UEnum]", typeof(EUnmarked));
        Reject("mismatched default", typeof(ABufferSnapshot));
        Reject("exactly one property attribute", typeof(ADuplicateProperty));
        Reject("void multicast delegate", typeof(AReturningDelegate));
        Reject("void multicast delegate", typeof(AEventDelegate));
        Reject("exactly one", typeof(ADuplicateDelegate));
        Console.WriteLine("PASS  typed live properties, enum validation and dynamic multicast delegates.");
    }

    private static void VerifyEnumLayout()
    {
        // Structs and containers transfer enum ordinals. A sparse high byte must
        // leave existing ordinals unchanged even if it is first in the source.
        Type[] owners = [typeof(AEnumTierProbe), typeof(UEnumTierMap)];
        VerifyDynamicReferences(owners);
        using var manifest = JsonDocument.Parse(Manifest(owners));
        var actor = manifest.RootElement.GetProperty("actors")[0];
        var entries = actor.GetProperty("enums")[0].GetProperty("entries").GetRawText();
        const string shape = "orbit-actor-v2/Orbit.ScriptExport.AEnumTierProbe|live:EProbeTier:Tier=EProbeTier::Idle:Idle=0:Active=7:Highest=254";
        ulong schema = System.Buffers.Binary.BinaryPrimitives.ReadUInt64LittleEndian(SHA256.HashData(Encoding.UTF8.GetBytes(shape)));
        if (entries != """[{"name":"Idle","value":0},{"name":"Active","value":7},{"name":"Highest","value":254}]""" ||
            entries != manifest.RootElement.GetProperty("objects")[0].GetProperty("enums")[0].GetProperty("entries").GetRawText() ||
            actor.GetProperty("schema").GetString() != schema.ToString("X16") ||
            !Program.Generate(owners, report: false).Contains("enum class EProbeTier : uint8\n{\n    Idle = 0,\n    Active = 7,\n    Highest = 254,"))
            throw new InvalidDataException("Sparse enum ordinals, explicit values and schemas must agree across owners and native export.");

        // Exercise the editor-only count limit without declaring 255 literals.
        foreach (int count in new[] { 254, 255 })
        {
            var surface = new ScriptSurface(owners[0]);
            surface.Enumerations[typeof(EProbeTier)] = new(typeof(EProbeTier),
                Enumerable.Range(0, count).Select(i => ($"Entry{i}", (byte)i)).ToArray());
            var editor = new EditorSchema();
            editor.Include(owners[0], surface);
            using var result = JsonDocument.Parse(editor.Serialize([owners[0]]));
            if (result.RootElement.GetProperty("actors").GetArrayLength() != (count == 254 ? 1 : 0))
                throw new InvalidDataException($"Incorrect UUserDefinedEnum classification for {count} entries.");
        }
        Console.WriteLine("PASS  sparse enum ordinals, schemas and editor entry count limit.");
    }

    private static void VerifyEvents()
    {
        var surface = new ScriptSurface(typeof(Game.AMonster));
        string output = Program.Generate([typeof(Game.AMonster)]);
        if (!surface.OverridesDamage || !surface.LiveSlots.ContainsKey(nameof(Game.AMonster.Health)) ||
            surface.LiveSlots.ContainsKey(nameof(Game.AMonster.MaxHealth)) ||
            !output.Contains("UFUNCTION(BlueprintCallable, BlueprintNativeEvent,") ||
            !output.Contains("virtual int32 ComputeDamage_Implementation(int32 Damage)") ||
            !output.Contains("UFUNCTION(BlueprintCallable, BlueprintImplementableEvent,") ||
            !output.Contains("void OnHealthChanged(int32 Remaining);") ||
            output.Contains("OnHealthChanged_Implementation") ||
            !output.Contains("return DispatchManagedDamage(") ||
            !output.Contains("Out = ComputeDamage(Argument);") ||
            !output.Contains("OnHealthChanged(Argument);"))
        {
            throw new InvalidDataException("Incomplete generated Actor property, event or virtual dispatch.");
        }
        Reject("generated public partial", typeof(ASnapshotAsLive));
        Reject("Conflicting Blueprint event", typeof(AConflictingEvents));
        Reject("partial methods", typeof(AOrdinaryEvent));
        Reject("Missing or invalid", typeof(ANoDefault));
        Reject("Missing or invalid", typeof(AWideningDefault));
    }

    private static void Reject(string expected, params Type[] types)
    {
        try
        {
            Program.Generate(types);
        }
        catch (InvalidDataException error) when (error.Message.Contains(expected, StringComparison.Ordinal))
        {
            return;
        }
        throw new InvalidDataException($"Accepted {types[0].Name} despite expected diagnostic '{expected}'.");
    }
}

[UClass]
public sealed class AEditorCalls : AActor
{
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public int Query()
    {
        return Query_Implementation();
    }

    private int Query_Implementation()
    {
        return 42;
    }

    [UFunction]
    public void ResetScore()
    {
    }

    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)]
    public void Notify(int count)
    {
    }

    [UFunction]
    public int Apply(int points)
    {
        return points;
    }
}

[UClass]
public sealed class AEditorFields : AActor
{
    [UProperty(42)]
    public int Points { get; private set; }
}

[UClass]
public sealed class AEditorWithDelegate : AActor
{
    [GeneratedBinding, UDelegate]
    public void Changed(int count)
    {
    }
}

[UClass]
public sealed class AEditorWithFrame : AActor
{
    [UFunction]
    public int Add(int a, int b)
    {
        return a + b;
    }

    [UFunction]
    public bool CanContinue(ref int count)
    {
        return count > 0;
    }

    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)]
    public FVector Current()
    {
        return default;
    }

    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public string Describe(FVector target, float weight, ref bool active, out string message, int amount)
    {
        return Describe_Implementation(target, weight, ref active, out message, amount);
    }

    private string Describe_Implementation(FVector target, float weight, ref bool active, out string message, int amount)
    {
        message = "";
        return message;
    }

    [UFunction]
    public int Increment(int count)
    {
        return count + 1;
    }

    [UFunction]
    public float Measure(float a, int b, int c, int d, int e, int f, int g, int h,
        int i, int j, int k, int l, int m, int n, int o, int p)
    {
        return a;
    }

    [UFunction]
    public void ResetValues(out float total)
    {
        total = 0;
    }
}

[UClass]
public sealed class AEditorWithArray : AActor
{
    [UFunction]
    public int[] ReadItems()
    {
        return [];
    }
}

[UClass]
public sealed class AEditorWithEnum : AActor
{
    [UFunction]
    public void UpdateMode(ref EProbeMode mode)
    {
    }
}

[UClass]
public sealed class AEditorWithObject : AActor
{
    [UFunction]
    public void AttachTarget(AActor? target)
    {
    }

    [UFunction]
    public UObject? EchoObject(UObject? item)
    {
        return item;
    }
}

[UEnum]
public enum EProbeMode : byte
{
    Active = 7,
    Idle = 0
}

[UEnum]
public enum EProbeTier : byte { Highest = 254, Idle = 0, Active = 7 }

[UClass]
public sealed class AEnumTierProbe : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public EProbeTier Tier { get; set; }
}

[UClass]
public sealed class UEnumTierMap : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public Dictionary<EProbeTier, int> Counts { get; set; } = [];
}

[UEnum]
public enum ENoZero : byte { Active = 1 }

[UEnum]
public enum EAlias : byte { Idle = 0, Waiting = 0 }

[UEnum]
public enum EReserved : byte { Idle, Mode_MAX }

[UEnum]
public enum EOverflow : byte { Idle, Active = 255 }

[UEnum]
public enum ECase : byte { Idle, IDLE }

[UEnum]
public enum EKeyword : byte { @class }

[UEnum]
public enum EReserved__Name : byte { Idle }

[UEnum]
public enum WrongPrefix : byte { Idle }

[UEnum]
public enum EInt32 { Idle }

public enum EUnmarked : byte { Idle }

[UClass]
public sealed class ABufferProbe : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public string Label { get; set; } = "";

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public FVector Waypoint { get; set; }

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public int[] Loot { get; set; } = [];

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public AActor? Ally { get; set; }

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public EProbeMode Mode { get; set; }

    [GeneratedBinding, UDelegate]
    public void Changed(int total)
    {
    }

    [GeneratedBinding, UDelegate]
    public void Finished()
    {
    }
}

[UClass]
public sealed class ABufferSnapshot : AActor
{
    [UProperty]
    public int[] Values { get; set; } = [];
}

[UClass]
public sealed class ADuplicateProperty : AActor
{
    [UProperty(0), OrbitProperty(0)]
    public int Amount { get; set; }
}

[UClass]
public sealed class AReturningDelegate : AActor
{
    [GeneratedBinding, UDelegate]
    public int Changed()
    {
        return 0;
    }
}

[UClass]
public sealed class AEventDelegate : AActor
{
    [GeneratedBinding, UDelegate(BlueprintNativeEvent = true)]
    public void Changed()
    {
    }
}

[UClass]
public sealed class ADuplicateDelegate : AActor
{
    [GeneratedBinding, UDelegate, UFunction]
    public void Changed()
    {
    }
}

[UClass]
public sealed class AProbeActor : AActor
{
    [UProperty(42)]
    public int Strength { get; private set; }

    [UFunction]
    public int Strike(int damage)
    {
        return Strength - damage;
    }
}

[UClass]
public sealed class ASnapshotAsLive : AActor
{
    [UProperty(0, BlueprintReadWrite = true)]
    public int Value { get; set; }
}

[UClass]
public sealed class AConflictingEvents : AActor
{
    [UFunction(BlueprintNativeEvent = true, BlueprintImplementableEvent = true)]
    public void Notify()
    {
    }
}

[UClass]
public sealed class AOrdinaryEvent : AActor
{
    [UFunction(BlueprintNativeEvent = true)]
    public void Notify()
    {
    }
}

[UClass]
public sealed class ANoDefault : AActor
{
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public void Notify()
    {
    }
}

[UClass]
public sealed class AWideningDefault : AActor
{
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public void Notify(int value)
    {
    }

    private void Notify_Implementation(long value)
    {
    }
}

[UClass]
public sealed class AOrbitProbeScriptComponent : AActor
{
}

public sealed class AUnmarkedActor : AActor
{
}

[UClass]
public sealed class MissingPrefix : AActor
{
}

[UClass]
public sealed class AWrongBase : ActorScript<int>
{
}

[UClass]
public sealed class AReservedMember : AActor
{
    [UProperty(1)]
    public int ScriptBridge { get; private set; }
}

[OrbitScript]
public sealed class EmptyScript : ActorScript<int>
{
}

[OrbitScript]
public sealed class ProbeScript : ActorScript<int>
{
    [OrbitProperty(1.25f)]
    public float Factor { get; private set; }

    [OrbitFunction]
    public int Query()
    {
        return State;
    }

    [OrbitFunction]
    public int Add(int points)
    {
        return State + points;
    }
}

[OrbitScript]
public sealed class WrongDefaultScript : ActorScript<int>
{
    [OrbitProperty(1)]
    public float Factor { get; private set; }
}

[OrbitScript]
public sealed class ReadOnlyScript : ActorScript<int>
{
    [OrbitProperty(1)]
    public int Limit { get; }
}

[OrbitScript]
public sealed class WrongSignatureScript : ActorScript<int>
{
    [OrbitFunction]
    public int Add(decimal points)
    {
        return (int)points;
    }
}

[UClass]
public sealed class ADoubleSlots : AActor
{
    [GeneratedBinding, UProperty(0.0, BlueprintReadWrite = true)] public double Progress { get; set; }
    [UProperty(1.0000000000000002)] public double Threshold { get; private set; }
}

[UClass]
public sealed class UDoubleObject : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public double Intensity { get; set; }
}

[UClass]
public sealed class ADoubleFunction : AActor
{
    [UFunction] public double ScaleValue(double input) => input;
}

[UClass]
public sealed class ANonFiniteDouble : AActor
{
    [UProperty(double.NaN)] public double Value { get; private set; }
}

[OrbitScript]
public sealed class ReservedParameterScript : ActorScript<int>
{
    [OrbitFunction]
    public int Add(int returnValue)
    {
        return returnValue;
    }
}

[OrbitScript]
public sealed class DuplicateMemberScript : ActorScript<int>
{
    [OrbitProperty(true)]
    public bool Active { get; private set; }

    [OrbitProperty(1)]
    public int BActive { get; private set; }
}

public sealed class UnmarkedScript : ActorScript<int>
{
    [OrbitProperty(1)]
    public int Limit { get; private set; }
}

[UClass]
public sealed partial class UInventoryProbe : UObject
{
    [GeneratedBinding, UProperty(3, BlueprintReadWrite = true)] public int Count { get; set; }
    [GeneratedBinding, UProperty(1.25f, BlueprintReadWrite = true)] public float Scale { get; set; }
    [GeneratedBinding, UProperty(true, VisibleInstanceOnly = true)] public bool Write { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public string Label { get; set; } = "";
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FVector Offset { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public int[] Data { get; set; } = [];
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public AActor? Ally { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UObject? Linked { get; set; }
}

[UClass] public sealed partial class UEmptyProbe : UObject { }
public sealed class UUnmarkedProbe : UObject { }
[UClass] public sealed class BadObjectName : UObject { }
[UClass]
public abstract class UZBaseProbe : UObject
{
    [GeneratedBinding, UProperty(3, BlueprintReadWrite = true)] public int Weight { get; set; }
    [GeneratedBinding, UDelegate] public void Notify(int points) { }
    [UFunction] public abstract int Score(int points);
}

[UClass]
public class UOpenProbe : UZBaseProbe
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public string Title { get; set; } = "";
    [GeneratedBinding, UDelegate] public void Update(UZBaseProbe? sender) { }
    public override int Score(int amount) => Weight + amount;
    [UFunction] public virtual string Visit(string text) => Title + text;
}

[UClass]
public sealed class UChildProbe : UOpenProbe
{
    [GeneratedBinding, UProperty(1, BlueprintReadWrite = true)] public int Age { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public string Label { get; set; } = "";
    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)] public void Activate() { }
    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)] public void Format(string text) { }
    public override int Score(int points) => base.Score(points) + 1;
    public override string Visit(string text) => base.Visit(text) + "!";
}

public class UMissingRoot : UObject { }
[UClass] public sealed class UParentMissing : UMissingRoot { }
[UClass] public sealed class UHideProbe : UOpenProbe { public new int Weight { get; set; } }
[UClass] public sealed class URepeatProbe : UOpenProbe
{
    [UFunction] public override int Score(int points) => 0;
}
[UClass] public sealed class UPrivateProbe : UObject { private UPrivateProbe() { } }
[UClass(DefaultPawn = true)] public sealed class UPlayerProbe : UObject { }
[UClass, ActorDefaults] public sealed class UActorDefaultsProbe : UObject { }
[UClass] public sealed class UOrbitManagedObject : UObject { }
[UClass] public sealed class UTexture2d : UObject { }
[UClass] public sealed class UProbeActor : UObject { }
[UClass] public sealed class UItemStack : UObject { }

[UClass]
public sealed class UObjectComponentProbe : UObject
{
    [DefaultComponent] public USceneComponent Root { get; private set; } = null!;
}

[UClass]
public sealed class UPreviewObjectProbe : UObject
{
    [EditorPreview("BadObject")] public static ScenePreview Preview() => throw new InvalidOperationException();
}

[UClass]
public sealed class UCallableProbe : UObject
{
    [UFunction] public int Activate(int amount) => amount;
}

[UClass]
public sealed class UObjectEventsProbe : UObject
{
    [GeneratedBinding, UProperty(0, BlueprintReadWrite = true)] public int Slot { get; set; }
    [GeneratedBinding, UProperty(0, BlueprintReadWrite = true)] public int Argument { get; set; }
    [GeneratedBinding, UProperty(0, BlueprintReadWrite = true)] public int Out { get; set; }
    [GeneratedBinding, UProperty(0, BlueprintReadWrite = true)] public int Frame { get; set; }

    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public int Apply(int delta) => Apply_Implementation(delta);
    private int Apply_Implementation(int delta) => delta;

    [GeneratedBinding, UDelegate] public void Changed(string reason, UObject? source) { }

    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)]
    public string Evaluate(string text, ref int points, out UObject? item) => Evaluate_Implementation(text, ref points, out item);
    private string Evaluate_Implementation(string text, ref int points, out UObject? item)
    {
        item = this;
        return text;
    }

    [GeneratedBinding, UDelegate] public void Finished(int total) { }
    [UFunction] public bool Inspect(EProbeMode mode) => mode == EProbeMode.Active;
    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)] public void Notify() { }
    [GeneratedBinding, UFunction(BlueprintImplementableEvent = true)] public FItemStack Preview() => new();
}

[UClass]
public sealed class UDelegateProbe : UObject
{
    [UDelegate] public void Changed() { }
}

[UClass]
public sealed class UInvalidNativeProbe : UObject
{
    [GeneratedBinding, UFunction(BlueprintNativeEvent = true)] public int Calculate(int value) => value;
}

[UClass]
public sealed class UInvalidSignalProbe : UObject
{
    [GeneratedBinding, UDelegate] public void Changed(ref int value) { }
}

[UClass]
public sealed class UReservedDispatchProbe : UObject
{
    [UFunction] public void DispatchBlueprint() { }
}

[UClass]
public sealed class UOverloadedProbe : UObject
{
    [UFunction] public void Run() { }
    [UFunction] public void Run(int value) { }
}

[UClass]
public sealed class UOptionalProbe : UObject
{
    [UFunction] public void Run(int value = 3) { }
}

[UClass]
public sealed class UShadowProbe : UObject
{
    [UFunction] public void Run(int callScriptFunction) { }
}

[UClass]
public sealed class USnapshotProbe : UObject
{
    [UProperty(1)] public int Points { get; set; }
}

[UClass]
public sealed class UAutomaticProbe : UObject
{
    [UProperty(1, BlueprintReadWrite = true)] public int Points { get; set; }
}

[UClass]
public sealed class UBadEnumProbe : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public ENoZero Mode { get; set; }
}

[UClass]
public sealed class UNonNullableActorProbe : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public AActor Target { get; set; } = null!;
}

[UClass]
public sealed class UReservedProbe : UObject
{
    [GeneratedBinding, UProperty(1, BlueprintReadWrite = true)] public int OrbitManagedType { get; set; }
}

[UClass]
public sealed class ALinkOwner : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UFirstLink? Head { get; set; }
}

[OrbitScript]
public sealed class LinkScript : ActorScript<int>
{
    [GeneratedBinding, UProperty(VisibleInstanceOnly = true)] public USecondLink? Tail { get; set; }
}

[UClass]
public sealed class UFirstLink : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public USecondLink? Next { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UFirstLink? Self { get; set; }
}

[UClass]
public sealed class USecondLink : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UFirstLink? Previous { get; set; }
}

[UClass]
public sealed class ANonNullLink : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UFirstLink Head { get; set; } = null!;
}

[UClass]
public sealed class APrivateLink : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UFirstLink? Head { get; private set; }
}

[UClass]
public sealed class AAutomaticLink : AActor
{
    [UProperty(BlueprintReadWrite = true)] public UFirstLink? Head { get; set; }
}

[UClass]
public sealed class AAssetLink : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UTexture? Asset { get; set; }
}

[UClass]
public sealed class AUnmarkedLink : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UUnmarkedProbe? Head { get; set; }
}

[UClass]
public sealed class ALinkArray : AActor
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public UFirstLink?[] Links { get; set; } = [];
}

[UClass]
public sealed class ALinkFunction : AActor
{
    [UFunction] public void Connect(UFirstLink? link) { }
}

[UStruct]
public struct FLinkBundle
{
    [UProperty] public UFirstLink? Primary { get; set; }
    [UProperty] public HashSet<USecondLink?> Seen { get; set; }
}

[UClass]
public sealed class ALinkBundleOwner : AActor
{
    [UFunction] public FLinkBundle Echo(FLinkBundle bundle) => bundle;
}

[UClass]
public sealed class ULinkDirectory : UObject
{
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public EProbeMode Mode { get; set; }
    [GeneratedBinding, UProperty(BlueprintReadWrite = true)] public FLinkBundle Current { get; set; }
    [GeneratedBinding, UProperty(VisibleInstanceOnly = true)] public FLinkBundle[] Bundles { get; set; } = [];

    [GeneratedBinding, UProperty(BlueprintReadWrite = true)]
    public Dictionary<string, UFirstLink?> ByName { get; set; } = [];

    [GeneratedBinding, UDelegate] public void Updated(UFirstLink? value) { }
    [UFunction] public UFirstLink? Swap(UFirstLink? item, ref USecondLink? other, out UFirstLink? previous)
    {
        previous = other?.Previous;
        other = item?.Next;
        return item;
    }
    [UFunction] public UFirstLink?[] Resolve(Dictionary<int, UFirstLink?> inputs, out HashSet<USecondLink?> others)
    {
        others = [];
        return [.. inputs.Values];
    }
}

[UClass]
public sealed class ANonNullCall : AActor
{
    [UFunction] public UFirstLink Echo(UFirstLink? value) => value!;
}

[UClass]
public sealed class ANonNullElements : AActor
{
    [UFunction] public void SetLinks(UFirstLink[] items) { }
}

[UClass]
public sealed class AUnmarkedCall : AActor
{
    [UFunction] public void SetLink(UUnmarkedProbe? value) { }
}

[UClass]
public sealed class AObjectKey : AActor
{
    [UFunction] public void SetLinks(Dictionary<UFirstLink, int> items) { }
}
