#if WITH_DEV_AUTOMATION_TESTS

#include "UnrealNetActions.h"
#include "UnrealNetFrameTest.h"
#include "UnrealNetFunctionTest.h"
#include "UnrealNetPropertyTest.h"
#include "UnrealNetReflection.h"
#include "UnrealNetSignalTest.h"

#include "Editor.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet2/StructureEditorUtils.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "OrbitManagedActor.h"
#include "OrbitScriptBuffer.h"
#include "StructUtils/UserDefinedStruct.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"

namespace UnrealNetPersistence
{
constexpr TCHAR ParentPath[] = TEXT("/Game/UnrealNet/Generated/CS_PersistentPickup");
constexpr TCHAR ChildPath[] = TEXT("/Game/UnrealNet/BP_PersistentPickup");
constexpr TCHAR MapPath[] = TEXT("/Game/UnrealNet/Tests/PersistenceMap");

FString LevelFilename()
{
    return FPackageName::LongPackageNameToFilename(MapPath, FPackageName::GetMapPackageExtension());
}

int32 ReadInt(UObject* Object, FName Name)
{
    const auto* Field = FindFProperty<FIntProperty>(Object->GetClass(), Name);
    return Field ? Field->GetPropertyValue_InContainer(Object) : MIN_int32;
}

bool CheckArrayLayout(UUserDefinedStruct* Type, uint8 Ordinal, const TArray<uint8>& Expected)
{
    if (Type->Status != UDSS_UpToDate)
        return false;
    // FField initializes its runtime class through its own operator new.
#if UE_VERSION_OLDER_THAN(5, 8, 0)
    auto Root = MakeUnique<FStructProperty>(nullptr, NAME_None, RF_Transient);
#else
    auto Root = MakeUnique<FStructProperty>(nullptr, NAME_None);
#endif
    Root->Struct = Type;
    FStructOnScope Instance(Type);
    TArray<uint8> Packet;
    Packet.SetNumZeroed(65536);
    auto Append = [&](uint8 Member)
    {
        // Kind 16: append the tagged integer 37 at a single struct member.
        const uint8 Request[]{4, 0, 0, 0, 11, 0, 0, 0, 1, 1, Member, 0, 0, 0, 6, 37, 0, 0, 0};
        FMemory::Memcpy(Packet.GetData(), Request, sizeof(Request));
        return FOrbitScriptBuffer::TransferNestedElement(Root.Get(), Instance.GetStructMemory(), Packet.GetData(),
                                                         Packet.Num(), true);
    };
    if (Append(Ordinal) != 1 || Append(1 - Ordinal) >= 0)
        return false;
    FStructOnScope Copy(Type);
    TArray<uint8> Encoded;
    return FOrbitScriptBuffer::EncodeStruct(Type, false, Instance.GetStructMemory(), Encoded) && Encoded == Expected &&
           FOrbitScriptBuffer::DecodeStruct(Type, false, Encoded, Copy.GetStructMemory()) &&
           Type->CompareScriptStruct(Instance.GetStructMemory(), Copy.GetStructMemory(), PPF_None);
}

bool CheckRecompiledStruct()
{
    TStrongObjectPtr<UUserDefinedStruct> Type(
        FStructureEditorUtils::CreateUserDefinedStruct(GetTransientPackage(), NAME_None, RF_Transient));
    if (!Type.IsValid() || FStructureEditorUtils::GetVarDesc(Type.Get()).Num() != 1)
        return false;
    // Removing the default bool changes both the array's ordinal and its offset on the same UDS object.
    const FGuid Flag = FStructureEditorUtils::GetVarDesc(Type.Get())[0].VarGuid;
    const FEdGraphPinType Array(UEdGraphSchema_K2::PC_Int, NAME_None, nullptr, EPinContainerType::Array, false,
                                FEdGraphTerminalType());
    return FStructureEditorUtils::AddVariable(Type.Get(), Array) &&
           CheckArrayLayout(Type.Get(), 1, {8, 0, 3, 1, 0, 0, 0, 37, 0, 0, 0}) &&
           FStructureEditorUtils::RemoveVariable(Type.Get(), Flag) &&
           CheckArrayLayout(Type.Get(), 0, {3, 1, 0, 0, 0, 37, 0, 0, 0});
}

struct FPickupPair
{
    UClass* Parent = nullptr;
    UBlueprint* Child = nullptr;
    AActor* BaseActor = nullptr;
    AActor* DerivedActor = nullptr;

    bool ResolveTypes()
    {
        Parent = FUnrealNetReflection::Find(TEXT("PlayLab.APersistentPickup"));
        Child = LoadObject<UBlueprint>(nullptr, TEXT("/Game/UnrealNet/BP_PersistentPickup.BP_PersistentPickup"));
        return IsValid(Parent) && Parent->IsChildOf(AOrbitManagedActor::StaticClass()) &&
               Parent->GetOutermost()->GetName() == ParentPath && IsValid(Child) && Child->GeneratedClass &&
               Child->ParentClass == Parent && Child->GeneratedClass->GetSuperClass() == Parent;
    }

    bool ResolveActors(UWorld* World)
    {
        if (!World || !ResolveTypes())
            return false;
        for (TActorIterator<AActor> It(World, Parent); It; ++It)
        {
            if (It->GetClass() == Parent && !BaseActor)
                BaseActor = *It;
            else if (It->GetClass() == Child->GeneratedClass && !DerivedActor)
                DerivedActor = *It;
            else
                return false;
        }
        return BaseActor && DerivedActor;
    }
};

class FCheckPersistence final : public IAutomationLatentCommand
{
    enum class EStage
    {
        Create,
        Compile,
        InsertMethod,
        Reload,
        Migrate,
        BeginPlay,
        Patch,
        Restore,
        End
    };

    FAutomationTestBase& Test;
    FString Source;
    FString RejectedCandidate;
    bool bMigrated;
    EStage Stage;
    TWeakObjectPtr<AActor> PlayingBase;
    TWeakObjectPtr<AActor> PlayingChild;
    TWeakObjectPtr<UEnum> OriginalTier;
    double Deadline = FPlatformTime::Seconds() + 90.0;

    bool Advance(EStage Next)
    {
        Stage = Next;
        Deadline = FPlatformTime::Seconds() + 90.0;
        return false;
    }

    bool Fail(const FString& Reason)
    {
        Test.AddError(FString::Printf(TEXT("Persistence stage %d: %s"), static_cast<int32>(Stage), *Reason));
        if (GEditor->IsPlaySessionInProgress())
            FEndPlayMapCommand().Update();
        return true;
    }

    bool CreateAssets(UWorld* World)
    {
        FString Error;
        if (!World || !FUnrealNetReflection::Persist(TEXT("APersistentPickup"), Error))
            return Fail(Error);
        FPickupPair Pair;
        if (!Pair.ResolveTypes())
            return Fail(TEXT("Expected persisted C# parent and its derived Blueprint."));
        if (FUnrealNetReflection::Persist(TEXT("APersistentPickup"), Error) || Error.IsEmpty())
            return Fail(TEXT("Creating the same asset twice should protect the user Blueprint."));
        FEdGraphPinType Pin;
        Pin.PinCategory = UEdGraphSchema_K2::PC_Int;
        if (!FBlueprintEditorUtils::AddMemberVariable(Pair.Child, TEXT("DisplayTier"), Pin, TEXT("9")))
            return Fail(TEXT("Cannot add a Blueprint-only variable to the child."));
        FBlueprintEditorUtils::SetBlueprintOnlyEditableFlag(Pair.Child, TEXT("DisplayTier"), false);
        FKismetEditorUtilities::CompileBlueprint(Pair.Child, EBlueprintCompileOptions::SkipSave);
        if (!Pair.ResolveTypes() || Pair.Child->Status == BS_Error)
            return Fail(TEXT("Cannot compile the child variable."));
        auto* Count = FindFProperty<FIntProperty>(Pair.Parent, TEXT("ActivationCount"));
        if (!Count)
            return Fail(TEXT("Missing inherited ActivationCount."));
        UObject* Defaults = Pair.Child->GeneratedClass->GetDefaultObject();
        Defaults->Modify();
        Count->SetPropertyValue_InContainer(Defaults, 17);
        FBlueprintEditorUtils::MarkBlueprintAsModified(Pair.Child);
        FKismetEditorUtilities::CompileBlueprint(Pair.Child, EBlueprintCompileOptions::SkipSave);
        if (!Pair.ResolveTypes() || Pair.Child->Status == BS_Error)
            return Fail(TEXT("Could not compile the derived Blueprint with its override."));
        Count = FindFProperty<FIntProperty>(Pair.Parent, TEXT("ActivationCount"));
        if (!Count)
            return Fail(TEXT("Lost inherited ActivationCount after the child compile."));

        FActorSpawnParameters Params;
        Params.bCreateActorPackage = false;
        Pair.BaseActor = World->SpawnActor<AActor>(Pair.Parent, FVector::ZeroVector, FRotator::ZeroRotator, Params);
        Pair.DerivedActor =
            World->SpawnActor<AActor>(Pair.Child->GeneratedClass, FVector(200, 0, 0), FRotator::ZeroRotator, Params);
        if (!Pair.BaseActor || !Pair.DerivedActor || ReadInt(Pair.BaseActor, TEXT("ActivationCount")) != 0 ||
            ReadInt(Pair.DerivedActor, TEXT("ActivationCount")) != 17)
            return Fail(TEXT("Spawned Actors did not inherit the parent and child defaults 0/17."));
        Count->SetPropertyValue_InContainer(Pair.BaseActor, 11);
        Count->SetPropertyValue_InContainer(Pair.DerivedActor, 37);
        auto* Tier = FindFProperty<FIntProperty>(Pair.DerivedActor->GetClass(), TEXT("DisplayTier"));
        if (!Tier || Tier->GetPropertyValue_InContainer(Pair.DerivedActor) != 9)
            return Fail(TEXT("Missing child variable or default."));
        Tier->SetPropertyValue_InContainer(Pair.DerivedActor, 42);
        World->MarkPackageDirty();

        FString Code;
        const TCHAR* Begin = TEXT("    public override void BeginPlay()\n    {\n        ActivationCount++;");
        const TCHAR* TierDeclaration = TEXT(
            "[UEnum]\npublic enum ELootTier : byte\n{\n    Common = 0,\n    Rare = 7,\n    Epic = 42\n}\n\n[UClass]");
        const FString Replacement = FString(TEXT(R"CS(    [UProperty(12, BlueprintReadWrite = true)]
    public partial int StackCount { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int Granted { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int LastReward { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int ScoreTimesTwo { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int LabelObserved { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int ExchangeResult { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int SignalCount { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int SignalValue { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int ShelfResult { get; set; }

    [UDelegate]
    public partial void LootSignal(AActor? source, UObject? asset, ELootTier tier, int[] items);

    [UFunction]
    public void CaptureSignal(AActor? source, UObject? asset, ELootTier tier, int[] items)
    {
        SignalCount++;
        SignalValue = MatchesPickup(source, asset) && tier == ELootTier.Epic &&
            items is [var revision, 7, 42] && revision == GameEntry.Revision ? 42 + 1000 * GameEntry.Revision : -1;
    }

    private bool MatchesPickup(AActor? source, UObject? asset)
    {
        return source != null && source.IsValid() && source.Id == Id && asset != null && asset.IsValid() &&
            asset.GetName() == GetLevel()?.GetName();
    }

    [UFunction]
    public UObject? EchoObject(UObject? item)
    {
        return item;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial int[] GetItems();

    private int[] GetItems_Implementation()
    {
        return [GameEntry.Revision, -7, int.MaxValue];
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial ELootTier ExchangeLoot(AActor? source, UObject? asset, ELootTier tier, int[] items,
        ref ELootTier nextTier, ref int[] inventory, out UObject? echo, out AActor? actorEcho, out int[] rewards);

    private ELootTier ExchangeLoot_Implementation(AActor? source, UObject? asset, ELootTier tier, int[] items,
        ref ELootTier nextTier, ref int[] inventory, out UObject? echo, out AActor? actorEcho, out int[] rewards)
    {
        echo = asset;
        actorEcho = source;
        rewards = [.. items];
        if (MatchesPickup(source, asset) && tier == ELootTier.Epic && nextTier == ELootTier.Rare &&
            inventory is [int.MinValue, 11] && items is [var revision, -7, int.MaxValue] && revision == GameEntry.Revision)
        {
            inventory = [.. inventory, (int)nextTier];
            nextTier = ELootTier.Common;
            return ELootTier.Epic;
        }
        if (source == null && asset == null && tier == ELootTier.Common && nextTier == ELootTier.Epic &&
            items.Length == 0 && inventory.Length == 0)
        {
            inventory = [-42];
            nextTier = ELootTier.Rare;
            return ELootTier.Rare;
        }
        return ELootTier.Common;
    }

    private int CheckShelf()
    {
        ELootTier next = ELootTier.Rare;
        int[] inventory = [int.MinValue, 11];
        ELootTier tier = ExchangeLoot(this, GetLevel(), ELootTier.Epic, GetItems(), ref next, ref inventory,
            out UObject? echo, out AActor? actorEcho, out int[] rewards);
        if (tier != ELootTier.Epic || next != ELootTier.Common || !MatchesPickup(actorEcho, echo) ||
            inventory is not [int.MinValue, 11, 7] || rewards is not [var revision, -7, int.MaxValue] ||
            revision != GameEntry.Revision)
        {
            return -1;
        }
        next = ELootTier.Epic;
        inventory = [];
        tier = ExchangeLoot(null, null, ELootTier.Common, [], ref next, ref inventory, out echo, out actorEcho, out rewards);
        return tier == ELootTier.Rare && next == ELootTier.Rare && actorEcho == null && echo == null &&
            inventory is [-42] && rewards.Length == 0 ? 42 + GameEntry.Revision : -1;
    }

    [UFunction]
    public string Mix(int points, float scale, bool enabled, string label, FVector position,
        ref int counter, ref string caption, out float ratio, out bool accepted, out FVector destination)
    {
        counter += points * GameEntry.Revision;
        caption += "|" + label;
        ratio = scale * GameEntry.Revision;
        accepted = enabled;
        destination = new FVector(position.X + 1, position.Y + 2, position.Z + 3);
        return label + "#" + counter;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial float ScaleScore(float amount, bool doubled);

    private float ScaleScore_Implementation(float amount, bool doubled)
    {
        return amount * (doubled ? 2 : 1) * GameEntry.Revision;
    }

    [UFunction(BlueprintImplementableEvent = true)]
    public partial void OnLabel(string text, FVector location, bool enabled);

    [UFunction]
    public void CaptureLabel(string text, FVector location, bool enabled)
    {
        LabelObserved = text == "拾取✓" && location == new FVector(11, 22, 33) && enabled
            ? GameEntry.Revision * 1000 + 9 : -1;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial FVector GetOffset();

    private FVector GetOffset_Implementation()
    {
        return new FVector(16777217.125, -2.25, GameEntry.Revision);
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial bool Exchange(string label, out int count, ref float amount, ref bool active,
        out string message, ref FVector position);

    private bool Exchange_Implementation(string label, out int count, ref float amount, ref bool active,
        out string message, ref FVector position)
    {
        count = 7 * GameEntry.Revision;
        amount += 1.25f * GameEntry.Revision;
        active = !active;
        message = label + "|" + count;
        position = new FVector(position.X + 0.5, position.Y, position.Z + 1);
        return true;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial void Decorate(ref int value, ref string caption);

    private void Decorate_Implementation(ref int value, ref string caption)
    {
        value += GameEntry.Revision;
        caption += "!";
    }

    private int CheckExchange()
    {
        float amount = -0.5f;
        bool active = false;
        FVector position = GetOffset();
        bool success = Exchange("拾取✓", out int count, ref amount, ref active, out string message, ref position);
        int value = count;
        Decorate(ref value, ref message);
        return success && count == 7 * GameEntry.Revision && amount == -0.5f + 1.25f * GameEntry.Revision &&
            active && value == count + GameEntry.Revision && message == "拾取✓|" + count + "!" &&
            position == new FVector(16777217.625, -2.25, GameEntry.Revision + 1) ? count : -1;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial int AdjustReward(int points);

    private int AdjustReward_Implementation(int points)
    {
        return points * GameEntry.Revision;
    }

    [UFunction(BlueprintImplementableEvent = true)]
    public partial void OnReward(int amount);

    [UFunction]
    public void RecordReward(int amount)
    {
        LastReward = amount + 100 * GameEntry.Revision;
    }

    [UFunction]
    public int Grant()
    {
        int reward = AdjustReward(7);
        OnReward(reward);
        return reward;
    }

    private void ActivatePickup()
    {
        ActivationCount++;
        PropertyResult = CheckProperties();
        StackResult = CheckStacks();
        InventoryResult = CheckInventory();
        PageResult = CheckLootPage();
        ScoreTimesTwo = (int)(2 * ScaleScore(2.5f, true));
        OnLabel("拾取✓", new FVector(11, 22, 33), true);
        ExchangeResult = CheckExchange();
        ShelfResult = CheckShelf();
        LootSignal(this, GetLevel(), ELootTier.Epic, [GameEntry.Revision, 7, 42]);
        Granted = Grant();
    }

    public override void BeginPlay()
    {
        _ = CountReloadAsync();)CS"));
        if (!FFileHelper::LoadFileToString(Code, *Source) || !Code.Contains(TEXT("class APersistentPickup : AActor")))
            return Fail(TEXT("Could not load the generated C# Actor."));
        Code.ReplaceInline(TEXT("\r\n"), TEXT("\n"), ESearchCase::CaseSensitive);
        // The component starts before Blueprint BeginPlay binds LootSignal. Defer the initial broadcast too.
        if (Code.ReplaceInline(TEXT("[UClass]"), TierDeclaration, ESearchCase::CaseSensitive) != 1 ||
            Code.ReplaceInline(TEXT("            ActivationCount++;"), TEXT("            ActivatePickup();"),
                               ESearchCase::CaseSensitive) != 1 ||
            Code.ReplaceInline(Begin, *Replacement, ESearchCase::CaseSensitive) != 1 ||
            !UnrealNetPropertyTest::ExtendSource(Code) ||
            !FFileHelper::SaveStringToFile(Code, *Source, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
            return Fail(TEXT("Could not extend the generated C# Actor."));
        return FUnrealNetActions::Start(TEXT("compile")) ? Advance(EStage::Compile)
                                                         : Fail(TEXT("Could not start C# compilation."));
    }

    bool OverrideAndInsert()
    {
        FPickupPair Pair;
        FString Error;
        if (!Pair.ResolveTypes() || !UnrealNetFunctionTest::AddOverrides(Pair.Parent, Pair.Child, Error) ||
            !UnrealNetFrameTest::AddOverrides(Pair.Parent, Pair.Child, Error) ||
            !UnrealNetSignalTest::AddBindings(Pair.Parent, Pair.Child, Error) ||
            !UnrealNetPropertyTest::AddStackEvent(Pair.Parent, Pair.Child, Error))
            return Fail(TEXT("Could not add Blueprint overrides: ") + Error);
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Pair.Child);
        FKismetEditorUtilities::CompileBlueprint(Pair.Child, EBlueprintCompileOptions::SkipSave);
        if (!Pair.ResolveTypes() || Pair.Child->Status == BS_Error)
            return Fail(TEXT("Failed to compile child overrides."));
        if (!Pair.ResolveActors(GEditor->GetEditorWorldContext().World()) ||
            !UnrealNetPropertyTest::SetOverrides(Pair.Child, Pair.BaseActor, Pair.DerivedActor, Error))
            return Fail(TEXT("Cannot initialize property overrides. ") + Error);
        // The new method sorts before every existing slot. Parent calls in the child must keep their targets.
        FString Code;
        const TCHAR* Before = TEXT("    private void ActivatePickup()");
        const FString Insert = FString(TEXT("    [UFunction]\n    public void Acknowledge()\n    {\n")) +
                               TEXT("        LastReward = 0;\n    }\n\n") + Before;
        if (!FFileHelper::LoadFileToString(Code, *Source) ||
            Code.ReplaceInline(Before, *Insert, ESearchCase::CaseSensitive) != 1 ||
            !FFileHelper::SaveStringToFile(Code, *Source, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
            return Fail(TEXT("Could not insert a new zero-argument UFunction."));
        Test.AddInfo(TEXT("Compiled K2 overrides and inserted a new function before the existing slots."));
        return FUnrealNetActions::Start(TEXT("compile")) ? Advance(EStage::InsertMethod)
                                                         : Fail(TEXT("Could not start second C# compile."));
    }

    bool RecordAssetGuids(UClass* Parent)
    {
        const auto* Blueprint = Cast<UBlueprint>(Parent->ClassGeneratedBy);
        const auto* Inventory = FindFProperty<FStructProperty>(Parent, TEXT("StoredInventory"));
        auto* Type = Inventory ? Cast<UUserDefinedStruct>(Inventory->Struct) : nullptr;
        if (!Blueprint || !Type || !Type->Guid.IsValid())
            return false;
        const TCHAR* Field = bMigrated ? TEXT("ValueTier") : TEXT("Tier");
        const auto* Member = FStructureEditorUtils::GetVarDesc(Type).FindByPredicate(
            [Field](const auto& Var) { return Var.FriendlyName.Equals(Field, ESearchCase::CaseSensitive); });
        const FName ArrayName(bMigrated ? TEXT("PickupEntryIds") : TEXT("PickupIds"));
        const auto* Array = Blueprint->NewVariables.FindByPredicate(
            [ArrayName](const auto& Var) { return Var.VarName == ArrayName; });
        if (!Member || !Member->VarGuid.IsValid() || !Array || !Array->VarGuid.IsValid())
            return false;
        const auto* Property = FindFProperty<FByteProperty>(Parent, TEXT("PickupTier"));
        UEnum* Tier = Property ? Property->GetIntPropertyEnum() : nullptr;
        if (!UnrealNetSignalTest::CheckTier(Tier, bMigrated) ||
            (!OriginalTier.IsExplicitlyNull() && OriginalTier.Get() != Tier))
            return false;
        OriginalTier = Tier;
        const FGuid PackageId = Tier->GetOutermost()->GetPersistentGuid();
        if (!PackageId.IsValid())
            return false;
        // Compare these across separate editor processes, including the cold load of the untouched map.
        Test.AddInfo(FString::Printf(TEXT("Asset GUIDs %s %s %s %s"), *Type->Guid.ToString(),
                                     *Member->VarGuid.ToString(), *Array->VarGuid.ToString(), *PackageId.ToString()));
        return true;
    }

    FString CheckMigrationRollback(UWorld* World)
    {
        FString Candidate;
        FGuid Id;
        if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetRollbackCandidate="), Candidate) ||
            !FGuid::ParseExact(Candidate, EGuidFormats::Digits, Id))
            return TEXT("Missing the compatible rollback candidate.");

        TMap<FString, TArray<uint8>> Originals;
        for (const TCHAR* Name : {TEXT("Structs/UE_FItemStack"), TEXT("Structs/UE_FInventoryState"),
                                  TEXT("Structs/UE_FLootPage"), TEXT("Enums/UE_ELootTier")})
        {
            const FString Package = FString(TEXT("/Game/UnrealNet/Generated/")) + Name;
            const FString File =
                FPackageName::LongPackageNameToFilename(Package, FPackageName::GetAssetPackageExtension());
            if (!FFileHelper::LoadFileToArray(Originals.Add(File), *File))
                return TEXT("Cannot snapshot the original generated asset: ") + File;
        }

        // Enum and struct assets are written first. Force the later generated parent save to fail.
        const FString Json = FPackageName::LongPackageNameToFilename(ParentPath, TEXT(".json"));
        IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
        if (!Files.FileExists(*Json) || Files.IsReadOnly(*Json) || !Files.SetReadOnly(*Json, true))
            return TEXT("Expected a writable test description: ") + Json;
        {
            ON_SCOPE_EXIT { Files.SetReadOnly(*Json, false); };
            FString Reason;
            if (FUnrealNetReflection::Publish(Candidate, Reason) || !Reason.Contains(TEXT("Cannot update generated file")) ||
                !Reason.EndsWith(TEXT("CS_PersistentPickup.json")))
                return TEXT("Expected the read-only parent description to block migration. ") + Reason;
        }
        if (Files.IsReadOnly(*Json))
            return TEXT("Could not restore write access to the test description.");
        for (const auto& Pair : Originals)
        {
            TArray<uint8> Current;
            if (!FFileHelper::LoadFileToArray(Current, *Pair.Key) || Current != Pair.Value)
                return TEXT("Rollback changed the saved asset: ") + Pair.Key;
        }
        FPickupPair Restored;
        FString Error;
        if (!Restored.ResolveActors(World) || Restored.Child->Status == BS_Error || !RecordAssetGuids(Restored.Parent) ||
            !UnrealNetPropertyTest::Verify(Restored.BaseActor, Restored.DerivedActor, 0, false, Error))
            return TEXT("Rollback did not recover the original Blueprint and instances. ") + Error;
        return {};
    }

    bool VerifyMap(UWorld* World)
    {
        FPickupPair Pair;
        if (!Pair.ResolveActors(World))
            return Fail(TEXT("Missing class, mismatched inheritance or missing/duplicate level Actors."));
        FString Error;
        if (!UnrealNetPropertyTest::Verify(Pair.BaseActor, Pair.DerivedActor, 0, bMigrated, Error))
            return Fail(Error);
        if (!RecordAssetGuids(Pair.Parent))
            return Fail(TEXT("Unexpected loot enum layout, replaced enum or missing asset GUID."));
        Test.AddInfo(
            TEXT("FItemStack defaults 0/5, instance overrides 11/37 and editable pickup properties verified."));
        UObject* Objects[] = {Pair.Parent->GetDefaultObject(), Pair.Child->GeneratedClass->GetDefaultObject(),
                              Pair.BaseActor, Pair.DerivedActor};
        const int32 Expected[] = {0, 17, 11, 37};
        for (SIZE_T Index = 0; Index < UE_ARRAY_COUNT(Objects); ++Index)
        {
            UObject* Object = Objects[Index];
            const int32 Count = ReadInt(Object, TEXT("ActivationCount"));
            const int32 Stack = ReadInt(Object, TEXT("StackCount"));
            if (Count != Expected[Index] || Stack != 12 || Object->HasAnyFlags(RF_Transient))
                return Fail(FString::Printf(TEXT("%s expected %d/12, observed %d/%d transient=%d"),
                                            *Object->GetPathName(), Expected[Index], Count, Stack,
                                            Object->HasAnyFlags(RF_Transient)));
        }
        if (ReadInt(Objects[1], TEXT("DisplayTier")) != 9 || ReadInt(Objects[3], TEXT("DisplayTier")) != 42 ||
            Pair.Parent->FindPropertyByName(TEXT("DisplayTier")))
            return Fail(FString::Printf(TEXT("DisplayTier expected 9/42 on child only, observed %d/%d, parent=%d"),
                                        ReadInt(Objects[1], TEXT("DisplayTier")),
                                        ReadInt(Objects[3], TEXT("DisplayTier")),
                                        Pair.Parent->FindPropertyByName(TEXT("DisplayTier")) != nullptr));
        Test.AddInfo(TEXT(
            "Persistent parent/child defaults 0/17, level instances 11/37, StackCount=12, child DisplayTier=9/42."));
        if (Stage == EStage::Reload && !RejectedCandidate.IsEmpty())
        {
            // The editor has the original map loaded. A same-name type change must not publish.
            if (FUnrealNetReflection::Publish(RejectedCandidate, Error) || !Error.Contains(TEXT("FItemStack.Legacy")))
                return Fail(TEXT("Expected rejection of the changed FItemStack.Legacy type. ") + Error);
            Test.AddInfo(TEXT("Rejected the incompatible FItemStack.Legacy candidate."));
            FString CaseCandidate;
            FGuid Id;
            Error.Reset();
            if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetCaseCandidate="), CaseCandidate) ||
                !FGuid::ParseExact(CaseCandidate, EGuidFormats::Digits, Id) ||
                FUnrealNetReflection::Publish(CaseCandidate, Error) || !Error.Contains(TEXT("FItemStack.Legacy")))
                return Fail(TEXT("Expected rejection of the case-only legacy rename. ") + Error);
            Test.AddInfo(TEXT("Rejected the case-only FItemStack.Legacy rename."));
            for (const TCHAR* Edit : {TEXT("Delete"), TEXT("Rename"), TEXT("Value"), TEXT("Insert")})
            {
                const FString Flag = FString::Printf(TEXT("UnrealNetEnum%s="), Edit);
                FString EnumCandidate;
                Error.Reset();
                if (!FParse::Value(FCommandLine::Get(), *Flag, EnumCandidate) ||
                    !FGuid::ParseExact(EnumCandidate, EGuidFormats::Digits, Id) ||
                    FUnrealNetReflection::Publish(EnumCandidate, Error) || !Error.Contains(TEXT("ELootTier")) ||
                    !UnrealNetSignalTest::CheckTier(OriginalTier.Get(), false))
                    return Fail(FString::Printf(TEXT("Expected rejection of ELootTier %s. %s"), Edit, *Error));
            }
            Test.AddInfo(TEXT("Rejected enum deletion, rename, renumbering and insertion."));
            const FString Failure = CheckMigrationRollback(World);
            if (!Failure.IsEmpty())
                return Fail(Failure);
            Test.AddInfo(TEXT("Restored original struct assets and overrides after a failed parent save."));
            bMigrated = true;
            return FUnrealNetActions::Start(TEXT("compile")) ? Advance(EStage::Migrate)
                                                             : Fail(TEXT("Cannot start FItemStack migration."));
        }
        if (Stage == EStage::Reload || Stage == EStage::Migrate)
        {
            // Leave the original child and map on disk. Reload must also read old, unloaded overrides.
            Test.AddInfo(TEXT("Verified migrated FItemStack defaults, overrides, nested arrays and maps."));
            FStartPIECommand(false).Update();
            return Advance(EStage::BeginPlay);
        }

        FSavePackageArgs Args;
        Args.TopLevelFlags = RF_Public | RF_Standalone;
        const FString File =
            FPackageName::LongPackageNameToFilename(ChildPath, FPackageName::GetAssetPackageExtension());
        if (!UPackage::SavePackage(Pair.Child->GetOutermost(), Pair.Child, *File, Args) ||
            !IFileManager::Get().MakeDirectory(*FPaths::GetPath(LevelFilename()), true) ||
            !UEditorLoadingAndSavingUtils::SaveMap(World, MapPath) || !FPackageName::DoesPackageExist(ParentPath) ||
            !FPaths::FileExists(LevelFilename()))
            return Fail(TEXT("Failed to save the persistence fixture."));
        Test.AddInfo(FString::Printf(TEXT("PID %u saved persistent C# Actor fixture."),
                                     FPlatformProcess::GetCurrentProcessId()));
        FStartPIECommand(false).Update();
        return Advance(EStage::BeginPlay);
    }

    bool CheckPlay()
    {
        UWorld* World = GEditor->PlayWorld;
        if (!World || World->WorldType != EWorldType::PIE || !World->HasBegunPlay())
            return false;
        FPickupPair Pair;
        if (!Pair.ResolveActors(World))
            return Fail(TEXT("Expected both saved Actors in PIE."));
        if (Stage == EStage::BeginPlay)
        {
            PlayingBase = Pair.BaseActor;
            PlayingChild = Pair.DerivedActor;
        }
        if (Pair.BaseActor != PlayingBase.Get() || Pair.DerivedActor != PlayingChild.Get())
            return Fail(TEXT("Reload replaced a saved Actor in PIE."));

        const int32 Step = Stage == EStage::BeginPlay ? 1 : Stage == EStage::Patch ? 2 : 3;
        const int32 Base = ReadInt(Pair.BaseActor, TEXT("ActivationCount"));
        const int32 Child = ReadInt(Pair.DerivedActor, TEXT("ActivationCount"));
        if (Base == 10 + Step && Child == 36 + Step)
            return false;
        if (Base != 11 + Step || Child != 37 + Step || ReadInt(Pair.BaseActor, TEXT("StackCount")) != 12 ||
            ReadInt(Pair.DerivedActor, TEXT("StackCount")) != 12 ||
            ReadInt(Pair.DerivedActor, TEXT("DisplayTier")) != 42)
            return Fail(FString::Printf(TEXT("PIE expected counts %d/%d, got %d/%d. StackCount must stay 12."),
                                        11 + Step, 37 + Step, Base, Child));
        Test.AddInfo(FString::Printf(TEXT("PIE persistent Actors %u/%u ActivationCount=%d/%d StackCount=12."),
                                     Pair.BaseActor->GetUniqueID(), Pair.DerivedActor->GetUniqueID(), Base, Child));
        const int32 Revision = Stage == EStage::Patch ? 2 : 1;
        const int32 BaseGrant = ReadInt(Pair.BaseActor, TEXT("Granted"));
        const int32 ChildGrant = ReadInt(Pair.DerivedActor, TEXT("Granted"));
        const int32 Recorded = ReadInt(Pair.DerivedActor, TEXT("LastReward"));
        if (BaseGrant != Revision * 7 || ChildGrant != BaseGrant + 5 || Recorded != ChildGrant + Revision * 100)
            return Fail(FString::Printf(TEXT("C# event round trip failed. Granted=%d/%d LastReward=%d"), BaseGrant,
                                        ChildGrant, Recorded));
        FString Error;
        if (!UnrealNetFunctionTest::Verify(Pair.BaseActor, Pair.DerivedActor, Revision, Error) ||
            !UnrealNetFrameTest::Verify(Pair.BaseActor, Pair.DerivedActor, Revision, Error))
            return Fail(Error);
        const int32 ParentScore = ReadInt(Pair.BaseActor, TEXT("ScoreTimesTwo"));
        const int32 ChildScore = ReadInt(Pair.DerivedActor, TEXT("ScoreTimesTwo"));
        const int32 Label = ReadInt(Pair.DerivedActor, TEXT("LabelObserved"));
        const int32 ParentExchange = ReadInt(Pair.BaseActor, TEXT("ExchangeResult"));
        const int32 ChildExchange = ReadInt(Pair.DerivedActor, TEXT("ExchangeResult"));
        const FString Summary =
            FString::Printf(TEXT("Typed V%d ScoreTimesTwo=%d/%d Label=%d Exchange=%d/%d."), Revision, ParentScore,
                            ChildScore, Label, ParentExchange, ChildExchange);
        if (ParentScore != 10 * Revision || ChildScore != ParentScore + 1 || Label != Revision * 1000 + 9 ||
            ReadInt(Pair.BaseActor, TEXT("LabelObserved")) != 0 || ParentExchange != 7 * Revision ||
            ChildExchange != ParentExchange)
            return Fail(Summary);
        Test.AddInfo(Summary);
        const int32 BaseCount = ReadInt(Pair.BaseActor, TEXT("SignalCount"));
        const int32 ChildCount = ReadInt(Pair.DerivedActor, TEXT("SignalCount"));
        const int32 BaseSignal = ReadInt(Pair.BaseActor, TEXT("SignalValue"));
        const int32 ChildSignal = ReadInt(Pair.DerivedActor, TEXT("SignalValue"));
        const int32 BaseShelf = ReadInt(Pair.BaseActor, TEXT("ShelfResult"));
        const int32 ChildShelf = ReadInt(Pair.DerivedActor, TEXT("ShelfResult"));
        const FString SignalSummary =
            FString::Printf(TEXT("Signal V%d Count=%d/%d Value=%d/%d Shelf=%d/%d."), Revision, BaseCount, ChildCount,
                            BaseSignal, ChildSignal, BaseShelf, ChildShelf);
        if (BaseCount != 0 || ChildCount != Step || BaseSignal != 0 || ChildSignal != 42 + 1000 * Revision ||
            BaseShelf != 42 + Revision || ChildShelf != BaseShelf)
            return Fail(SignalSummary);
        if (!UnrealNetSignalTest::Verify(Pair.BaseActor, Pair.DerivedActor, Revision, bMigrated, Error))
            return Fail(Error);
        Test.AddInfo(SignalSummary);
        if (!UnrealNetPropertyTest::Verify(Pair.BaseActor, Pair.DerivedActor, Step, bMigrated, Error))
            return Fail(Error);
        Test.AddInfo(FString::Printf(TEXT("Properties V%d Reward=%d/%d."), Revision,
                                     ReadInt(Pair.BaseActor, TEXT("PropertyResult")),
                                     ReadInt(Pair.DerivedActor, TEXT("PropertyResult"))));
        const int32 BaseStacks = ReadInt(Pair.BaseActor, TEXT("StackResult"));
        const int32 ChildStacks = ReadInt(Pair.DerivedActor, TEXT("StackResult"));
        const int32 Observed = ReadInt(Pair.DerivedActor, TEXT("StackObserved"));
        const FString StackSummary =
            FString::Printf(TEXT("Stacks V%d Result=%d/%d Observed=%d."), Revision, BaseStacks, ChildStacks, Observed);
        if (BaseStacks != 1000 * Revision + ReadInt(Pair.BaseActor, TEXT("PropertyResult")) ||
            ChildStacks != 1000 * Revision + ReadInt(Pair.DerivedActor, TEXT("PropertyResult")) ||
            ReadInt(Pair.BaseActor, TEXT("StackObserved")) != 0 ||
            Observed != 100 * Revision + ReadInt(Pair.DerivedActor, TEXT("PropertyResult")))
            return Fail(StackSummary);
        Test.AddInfo(StackSummary);
        const int32 BaseState = ReadInt(Pair.BaseActor, TEXT("InventoryResult"));
        const int32 ChildState = ReadInt(Pair.DerivedActor, TEXT("InventoryResult"));
        const int32 Captured = ReadInt(Pair.DerivedActor, TEXT("InventoryObserved"));
        const FString StateSummary = FString::Printf(TEXT("Inventory V%d Current=%d/%d Observed=%d."), Revision,
                                                     BaseState, ChildState, Captured);
        if (BaseState != 100 + ReadInt(Pair.BaseActor, TEXT("PropertyResult")) ||
            ChildState != 100 + ReadInt(Pair.DerivedActor, TEXT("PropertyResult")) ||
            ReadInt(Pair.BaseActor, TEXT("InventoryObserved")) != 0 || Captured != 1000 * Revision + ChildState)
            return Fail(StateSummary);
        Test.AddInfo(StateSummary);
        const int32 BasePage = ReadInt(Pair.BaseActor, TEXT("PageResult"));
        const int32 ChildPage = ReadInt(Pair.DerivedActor, TEXT("PageResult"));
        const int32 PageEvent = ReadInt(Pair.DerivedActor, TEXT("PageObserved"));
        const FString PageSummary =
            FString::Printf(TEXT("LootPage V%d First=%d/%d Observed=%d."), Revision, BasePage, ChildPage, PageEvent);
        if (BasePage != BaseState + 100 || ChildPage != ChildState + 100 ||
            ReadInt(Pair.BaseActor, TEXT("PageObserved")) != 0 || PageEvent != 1000 * Revision + ChildPage)
            return Fail(PageSummary);
        Test.AddInfo(PageSummary);
        Test.AddInfo(FString::Printf(TEXT("UFunction V%d Grant=%d/%d LastReward=%d. Event and parent call passed."),
                                     Revision, BaseGrant, ChildGrant, Recorded));
        if (Stage == EStage::BeginPlay)
            return FUnrealNetActions::Start(TEXT("patch")) ? Advance(EStage::Patch) : Fail(TEXT("Patch failed."));
        if (Stage == EStage::Patch)
            return FUnrealNetActions::Start(TEXT("restore")) ? Advance(EStage::Restore) : Fail(TEXT("Restore failed."));
        FEndPlayMapCommand().Update();
        return Advance(EStage::End);
    }

  public:
    FCheckPersistence(FAutomationTestBase& InTest, FString InSource, bool bCreate, FString InRejectedCandidate)
        : Test(InTest), Source(MoveTemp(InSource)), RejectedCandidate(MoveTemp(InRejectedCandidate)),
          bMigrated(!bCreate && RejectedCandidate.IsEmpty()), Stage(bCreate ? EStage::Create : EStage::Reload)
    {
    }

    bool Update() override
    {
        if (FPlatformTime::Seconds() >= Deadline)
            return Fail(TEXT("Timed out."));
        if (FUnrealNetActions::IsBusy())
            return false;
        if (Stage != EStage::Reload && Stage != EStage::BeginPlay && !FUnrealNetActions::Succeeded())
            return Fail(TEXT("C# editor action failed. Check LogUnrealNetEditor."));
        if (Stage == EStage::Create)
            return CreateAssets(GEditor->GetEditorWorldContext().World());
        if (Stage == EStage::Compile)
            return OverrideAndInsert();
        if (Stage == EStage::InsertMethod || Stage == EStage::Migrate)
            return VerifyMap(GEditor->GetEditorWorldContext().World());
        if (Stage == EStage::Reload)
        {
            UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(LevelFilename());
            if (!World || World->GetOutermost()->GetName() != MapPath)
                return Fail(TEXT("Could not reopen the saved map."));
            return VerifyMap(World);
        }
        if (Stage == EStage::End)
        {
            if (GEditor->IsPlaySessionInProgress() || GEditor->PlayWorld)
                return false;
            Test.AddInfo(FString::Printf(TEXT("PID %u verified persistent C# Actor fixture."),
                                         FPlatformProcess::GetCurrentProcessId()));
            return true;
        }
        return CheckPlay();
    }
};
} // namespace UnrealNetPersistence

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetPersistentActorTest, "UnrealNet.Editor.PersistentActor",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetPersistentActorTest::RunTest(const FString&)
{
    using namespace UnrealNetPersistence;
    FString Mode;
    if (!FParse::Value(FCommandLine::Get(), TEXT("UnrealNetPersistence="), Mode))
    {
        AddInfo(TEXT("Skipped. Run Test-Editor.ps1 on a disposable PlayLab project."));
        return true;
    }
    const bool bCreate = Mode == TEXT("Create");
    FString Candidate;
    FGuid Id;
    const bool bMigrate = Mode == TEXT("Migrate") &&
                          FParse::Value(FCommandLine::Get(), TEXT("UnrealNetGuardCandidate="), Candidate) &&
                          FGuid::ParseExact(Candidate, EGuidFormats::Digits, Id);
    FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    const FString Source = Folder / TEXT("Managed/APersistentPickup.cs");
    TArray<UPackage*> Dirty;
    FEditorFileUtils::GetDirtyWorldPackages(Dirty);
    if ((!bCreate && !bMigrate && Mode != TEXT("Reload")) || !Folder.Contains(TEXT("/out/")) ||
        FCString::Strcmp(FApp::GetProjectName(), TEXT("PlayLab")) != 0 || !GEditor ||
        GEditor->IsPlaySessionInProgress() || FUnrealNetActions::IsBusy() || !Dirty.IsEmpty())
    {
        AddError(TEXT("Use a clean temporary out/.../PlayLab editor and Create, Migrate with a candidate, or Reload."));
        return false;
    }
    if (!CheckRecompiledStruct())
    {
        AddError(TEXT("Unexpected nested array access or snapshot after recompiling a transient struct."));
        return false;
    }
    AddInfo(TEXT("Verified nested access and snapshots across a same-object struct recompile."));
    if (bCreate)
    {
        if (FPaths::FileExists(Source) || FPackageName::DoesPackageExist(ParentPath) ||
            FPackageName::DoesPackageExist(ChildPath) || FPaths::FileExists(LevelFilename()) ||
            !FAutomationEditorCommonUtils::CreateNewMap() ||
            GEditor->GetEditorWorldContext().World()->IsPartitionedWorld())
        {
            AddError(TEXT("Expected unused fixture paths and a non-partitioned map."));
            return false;
        }
        if (!FUnrealNetActions::Start(TEXT("actor"), TEXT("APersistentPickup")))
        {
            AddError(TEXT("Failed to create APersistentPickup."));
            return false;
        }
    }
    AddCommand(new FCheckPersistence(*this, Source, bCreate, MoveTemp(Candidate)));
    return true;
}

#endif
