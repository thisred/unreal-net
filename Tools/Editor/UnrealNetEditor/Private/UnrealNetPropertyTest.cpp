#include "UnrealNetPropertyTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Event.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UnrealNetInventoryTest.h"
#include "UnrealNetLootPageTest.h"
#include "UnrealNetStructArrayTest.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace UnrealNetPropertyTest
{
bool ExtendSource(FString& Source)
{
    const TCHAR* Declaration = TEXT(R"CS([UStruct]
public struct FItemStack
{
    public FItemStack()
    {
    }

    [UProperty]
    public int Count { get; set; }

    [UProperty]
    public int Legacy { get; set; }

    [UProperty]
    public float Weight { get; set; }

    [UProperty]
    public bool IsRare { get; set; }

    [UProperty]
    public string Label { get; set; } = string.Empty;

    [UProperty]
    public FVector Offset { get; set; }

    [UProperty]
    public int[] Ids { get; set; } = [];
}

[UClass])CS");
    const TCHAR* Properties = TEXT(R"CS(    [UProperty(BlueprintReadWrite = true)]
    public partial FItemStack Reward { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial FItemStack[] Backpack { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int StackResult { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int StackObserved { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial string PickupLabel { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial FVector PickupOffset { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial int[] PickupIds { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial AActor? PickupSource { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial UObject? PickupAsset { get; set; }

    [UProperty(BlueprintReadWrite = true)]
    public partial ELootTier PickupTier { get; set; }

    [UProperty(0, BlueprintReadWrite = true)]
    public partial int PropertyResult { get; set; }

    private static FItemStack MakeStack(int count)
    {
        return new FItemStack
        {
            Count = count, Weight = count + 0.25f, IsRare = count % 2 != 0, Label = "战利品✓" + count,
            Offset = new FVector(count + 0.5, -2.25, 3), Ids = [count, -7, int.MaxValue]
        };
    }

    private static bool MatchesStack(FItemStack stack, int count)
    {
        return stack.Count == count && stack.Weight == count + 0.25f && stack.IsRare == (count % 2 != 0) &&
            stack.Label == "战利品✓" + count && stack.Offset == new FVector(count + 0.5, -2.25, 3) &&
            stack.Ids is [var id, -7, int.MaxValue] && id == count;
    }

    private static bool MatchesBag(FItemStack[] bag, int count, bool expanded)
    {
        return bag.Length == (expanded ? 3 : 2) && MatchesStack(bag[0], count) && MatchesStack(bag[1], -count) &&
            (!expanded || MatchesStack(bag[2], 100 + count));
    }

    private bool HasPickupState(int count, bool linked)
    {
        return MatchesStack(Reward, count) && MatchesBag(Backpack, count, linked) &&
            PickupLabel == "背包📦" + count && PickupOffset == new FVector(16777217.125, count, -2.5) &&
            PickupIds is [var first, 0, 42] && first == -count &&
            PickupTier == (linked ? ELootTier.Rare : ELootTier.Epic) &&
            (linked ? MatchesPickup(PickupSource, PickupAsset) : PickupSource == null && PickupAsset == null);
    }

    private int CheckProperties()
    {
        int previous = PropertyResult == 0 ? ActivationCount - 1 : PropertyResult;
        bool linked = GameEntry.Revision == 2;
        if (!HasPickupState(previous, linked))
        {
            return -1;
        }
        FItemStack stack = Reward;
        stack.Count += GameEntry.Revision;
        stack.Weight += GameEntry.Revision;
        stack.IsRare = stack.Count % 2 != 0;
        stack.Label = "战利品✓" + stack.Count;
        stack.Offset = stack.Offset with { X = stack.Offset.X + GameEntry.Revision };
        stack.Ids[0] = stack.Count;
        Reward = stack;
        Backpack = [];
        if (Backpack.Length != 0)
        {
            return -3;
        }
        Backpack = linked ? [stack, MakeStack(-stack.Count)] :
            [stack, MakeStack(-stack.Count), MakeStack(stack.Count + 100)];
        PickupLabel = "背包📦" + stack.Count;
        PickupOffset = PickupOffset with { Y = stack.Count };
        PickupIds = [-stack.Count, 0, 42];
        PickupSource = linked ? null : this;
        PickupAsset = linked ? null : GetLevel();
        PickupTier = linked ? ELootTier.Epic : ELootTier.Rare;
        return HasPickupState(previous + GameEntry.Revision, !linked) ? stack.Count : -2;
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial FItemStack ExchangeStack(FItemStack offered, ref FItemStack held, out FItemStack spare);

    private FItemStack ExchangeStack_Implementation(FItemStack offered, ref FItemStack held, out FItemStack spare)
    {
        spare = held;
        held = offered;
        return MakeStack(offered.Count + GameEntry.Revision);
    }

    [UFunction(BlueprintNativeEvent = true)]
    public partial FItemStack[] ExchangeStacks(FItemStack[] offered, ref FItemStack[] held, out FItemStack[] spare);

    private FItemStack[] ExchangeStacks_Implementation(FItemStack[] offered, ref FItemStack[] held, out FItemStack[] spare)
    {
        spare = held;
        held = offered;
        return offered.Length < 2 ? offered : [offered[1], offered[0], MakeStack(GameEntry.Revision)];
    }

    [UFunction]
    public FItemStack InspectStack(FItemStack sample, FItemStack[] batch, ref FItemStack carried, out FItemStack[] copies)
    {
        copies = [carried, .. batch];
        carried = sample;
        return MakeStack(sample.Count + GameEntry.Revision);
    }

    [UFunction(BlueprintImplementableEvent = true)]
    public partial void OnStacks(FItemStack sample, FItemStack[] batch);

    [UFunction]
    public void CaptureStacks(FItemStack sample, FItemStack[] batch)
    {
        StackObserved = MatchesStack(sample, PropertyResult) && MatchesBag(batch, PropertyResult, GameEntry.Revision == 1)
            ? 100 * GameEntry.Revision + sample.Count : -1;
    }

    private int CheckStacks()
    {
        int count = PropertyResult;
        FItemStack held = MakeStack(-count);
        FItemStack result = ExchangeStack(Reward, ref held, out FItemStack spare);
        if (!MatchesStack(result, count + GameEntry.Revision) || !MatchesStack(held, count) || !MatchesStack(spare, -count))
        {
            return -1;
        }
        FItemStack[] bag = [MakeStack(0)];
        FItemStack[] returned = ExchangeStacks(Backpack, ref bag, out FItemStack[] previous);
        if (!MatchesBag(bag, count, GameEntry.Revision == 1) || previous.Length != 1 || !MatchesStack(previous[0], 0) ||
            returned.Length != 3 || !MatchesStack(returned[0], -count) || !MatchesStack(returned[1], count) ||
            !MatchesStack(returned[2], GameEntry.Revision))
        {
            return -2;
        }
        returned = ExchangeStacks([], ref bag, out previous);
        if (returned.Length != 0 || bag.Length != 0 || !MatchesBag(previous, count, GameEntry.Revision == 1))
        {
            return -3;
        }
        OnStacks(Reward, Backpack);
        return 1000 * GameEntry.Revision + count;
    }

    private void ActivatePickup())CS");
    return Source.ReplaceInline(TEXT("[UClass]"), Declaration, ESearchCase::CaseSensitive) == 1 &&
           Source.ReplaceInline(TEXT("    private void ActivatePickup()"), Properties, ESearchCase::CaseSensitive) ==
               1 &&
           UnrealNetInventoryTest::ExtendSource(Source) && UnrealNetLootPageTest::ExtendSource(Source);
}

namespace
{
using K2 = UEdGraphSchema_K2;

bool Connect(UEdGraphNode* From, FName Output, UEdGraphNode* To, FName Input)
{
    UEdGraphPin* Out = From->FindPin(Output, EGPD_Output);
    UEdGraphPin* In = To->FindPin(Input, EGPD_Input);
    return Out && In && From->GetSchema()->TryCreateConnection(Out, In);
}

template <typename T>
const T* Member(const UScriptStruct* Struct, const TCHAR* Name)
{
    for (TFieldIterator<FProperty> It(Struct); It; ++It)
        if (Struct->GetAuthoredNameForField(*It) == Name)
            return CastField<T>(*It);
    return nullptr;
}

bool Editable(const FProperty* Property)
{
    return Property && Property->HasAllPropertyFlags(CPF_Edit | CPF_BlueprintVisible) &&
           !Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly | CPF_EditConst | CPF_DisableEditOnInstance |
                                          CPF_Transient);
}

struct FCollections
{
    const FMapProperty* Counts;
    const FSetProperty* Flags;

    bool Valid() const
    {
        return Editable(Counts) && Editable(Flags) && Counts->KeyProp->IsA<FIntProperty>() &&
               Counts->ValueProp->IsA<FIntProperty>() && Flags->ElementProp->IsA<FIntProperty>();
    }

    template <typename T>
    void Set(T* Container, int32 N) const
    {
        FScriptMapHelper Map(Counts, Counts->ContainerPtrToValuePtr<void>(Container));
        FScriptSetHelper SetValues(Flags, Flags->ContainerPtrToValuePtr<void>(Container));
        Map.EmptyValues();
        SetValues.EmptyElements();
        const int32 Key = -7, Other = 42, Negative = -N, Max = MAX_int32;
        Map.AddPair(&Key, &N);
        Map.AddPair(&Other, &Negative);
        SetValues.AddElement(&N);
        SetValues.AddElement(&Key);
        SetValues.AddElement(&Max);
    }

    template <typename T>
    bool Matches(T* Container, int32 N) const
    {
        FScriptMapHelper Map(Counts, Counts->ContainerPtrToValuePtr<void>(Container));
        FScriptSetHelper SetValues(Flags, Flags->ContainerPtrToValuePtr<void>(Container));
        const int32 Key = -7, Other = 42, Max = MAX_int32;
        const auto* A = Map.FindValueFromHash(&Key);
        const auto* B = Map.FindValueFromHash(&Other);
        const auto* Value = CastFieldChecked<FIntProperty>(Counts->ValueProp);
        return Map.Num() == 2 && A && B && Value->GetPropertyValue(A) == N && Value->GetPropertyValue(B) == -N &&
               SetValues.Num() == 3 && SetValues.FindElementIndex(&N) != INDEX_NONE &&
               SetValues.FindElementIndex(&Key) != INDEX_NONE && SetValues.FindElementIndex(&Max) != INDEX_NONE;
    }
};

struct FProperties
{
    const FStructProperty* Page;
    const FArrayProperty* Entries;
    const FMapProperty* Indexed;
    const FMapProperty* Stocks;
    const FMapProperty* ById;
    const FMapProperty* Scores;
    const FMapProperty* ByTier;
    const FArrayProperty* Assets;
    const FSetProperty* Sources;
    const FMapProperty* Links;
    const FStructProperty* Inventory;
    const FStructProperty* Current;
    const FByteProperty* TierField;
    const FObjectProperty* Asset;
    const FObjectProperty* Source;
    FCollections Nested;
    FCollections Independent;
    const FStructProperty* Reward;
    const FArrayProperty* Backpack;
    const FStrProperty* PickupLabel;
    const FStructProperty* PickupOffset;
    const FArrayProperty* PickupIds;
    const FObjectProperty* PickupSource;
    const FObjectProperty* PickupAsset;
    const FByteProperty* PickupTier;
    const FIntProperty* Result;
    const FIntProperty* Count;
    const FIntProperty* Legacy;
    const FIntProperty* Bonus;
    const FArrayProperty* History;
    const FFloatProperty* Weight;
    const FBoolProperty* IsRare;
    const FStrProperty* Label;
    const FStructProperty* Offset;
    const FArrayProperty* Ids;

    bool StackArray(const FArrayProperty* Property) const
    {
        const auto* Element = Property ? CastField<FStructProperty>(Property->Inner) : nullptr;
        return Element && Element->Struct == Reward->Struct;
    }

    bool ResolvePage(UClass* Parent)
    {
        Page = FindFProperty<FStructProperty>(Parent, TEXT("CatalogPage"));
        if (!Editable(Page) || !Page->Struct || !Page->Struct->IsA<UUserDefinedStruct>() ||
            Page->Struct->GetPathName() != TEXT("/Game/UnrealNet/Generated/Structs/UE_FLootPage.UE_FLootPage"))
            return false;
        Entries = Member<FArrayProperty>(Page->Struct, TEXT("Entries"));
        Indexed = Member<FMapProperty>(Page->Struct, TEXT("Indexed"));
        Stocks = Member<FMapProperty>(Page->Struct, TEXT("Stocks"));
        // The inventory type keeps its package as its C# name and nested FItemStack size change.
        const auto* Stock = Stocks ? CastField<FStructProperty>(Stocks->ValueProp) : nullptr;
        if (!Editable(Stocks) || !Stocks->KeyProp->IsA<FIntProperty>() || !Stock ||
            Stock->Struct != Inventory->Struct || Stock->GetSize() != Inventory->Struct->GetStructureSize())
            return false;
        ById = FindFProperty<FMapProperty>(Parent, TEXT("CatalogById"));
        Scores = FindFProperty<FMapProperty>(Parent, TEXT("CatalogScores"));
        ByTier = FindFProperty<FMapProperty>(Parent, TEXT("CatalogByTier"));
        Assets = FindFProperty<FArrayProperty>(Parent, TEXT("CatalogAssets"));
        Sources = FindFProperty<FSetProperty>(Parent, TEXT("CatalogSources"));
        Links = FindFProperty<FMapProperty>(Parent, TEXT("CatalogLinks"));
        for (const FMapProperty* Map : {Indexed, ById, ByTier})
        {
            const auto* Value = Map ? CastField<FStructProperty>(Map->ValueProp) : nullptr;
            if (!Editable(Map) || !Value || Value->Struct != Reward->Struct)
                return false;
        }
        const auto* Key = CastField<FByteProperty>(ByTier->KeyProp);
        const auto* AssetType = Assets ? CastField<FObjectProperty>(Assets->Inner) : nullptr;
        const auto* ActorType = Sources ? CastField<FObjectProperty>(Sources->ElementProp) : nullptr;
        const auto* LinkType = Links ? CastField<FObjectProperty>(Links->ValueProp) : nullptr;
        return Editable(Entries) && StackArray(Entries) && Indexed->KeyProp->IsA<FIntProperty>() &&
               ById->KeyProp->IsA<FIntProperty>() && Key && Key->Enum == PickupTier->Enum && Editable(Scores) &&
               Scores->KeyProp->IsA<FStrProperty>() && Scores->ValueProp->IsA<FIntProperty>() && Editable(Assets) &&
               AssetType && AssetType->PropertyClass == UObject::StaticClass() && Editable(Sources) && ActorType &&
               ActorType->PropertyClass == AActor::StaticClass() && Editable(Links) &&
               Links->KeyProp->IsA<FStrProperty>() && LinkType && LinkType->PropertyClass == UObject::StaticClass();
    }

    bool Resolve(UClass* Parent, bool bMigrated, FString& Error)
    {
        Reward = FindFProperty<FStructProperty>(Parent, TEXT("Reward"));
        if (!Reward || !Reward->Struct || !Reward->Struct->IsA<UUserDefinedStruct>() ||
            Reward->Struct->GetPathName() != TEXT("/Game/UnrealNet/Generated/Structs/UE_FItemStack.UE_FItemStack"))
        {
            Error = TEXT("Reward must reference the saved UE_FItemStack user-defined struct.");
            return false;
        }
        const UScriptStruct* Struct = Reward->Struct;
        Backpack = FindFProperty<FArrayProperty>(Parent, TEXT("Backpack"));
        if (!Editable(Backpack) || !StackArray(Backpack))
        {
            Error = TEXT("Expected editable TArray<UE_FItemStack> Backpack.");
            return false;
        }
        Count = Member<FIntProperty>(Struct, TEXT("Count"));
        Legacy = Member<FIntProperty>(Struct, TEXT("Legacy"));
        Bonus = Member<FIntProperty>(Struct, TEXT("Bonus"));
        History = Member<FArrayProperty>(Struct, TEXT("History"));
        if (bMigrated ? (Member<FProperty>(Struct, TEXT("Legacy")) || !Editable(Bonus) || !Editable(History) ||
                         !History->Inner->IsA<FIntProperty>())
                      : (!Editable(Legacy) || Bonus || History))
        {
            Error = TEXT("Unexpected FItemStack layout before or after migration.");
            return false;
        }
        Weight = Member<FFloatProperty>(Struct, TEXT("Weight"));
        IsRare = Member<FBoolProperty>(Struct, TEXT("IsRare"));
        Label = Member<FStrProperty>(Struct, TEXT("Label"));
        Offset = Member<FStructProperty>(Struct, TEXT("Offset"));
        Ids = Member<FArrayProperty>(Struct, TEXT("Ids"));
        PickupLabel = FindFProperty<FStrProperty>(Parent, TEXT("PickupLabel"));
        PickupOffset = FindFProperty<FStructProperty>(Parent, TEXT("PickupOffset"));
        PickupIds = FindFProperty<FArrayProperty>(Parent, bMigrated ? TEXT("PickupEntryIds") : TEXT("PickupIds"));
        PickupSource = FindFProperty<FObjectProperty>(Parent, TEXT("PickupSource"));
        PickupAsset = FindFProperty<FObjectProperty>(Parent, TEXT("PickupAsset"));
        PickupTier = FindFProperty<FByteProperty>(Parent, TEXT("PickupTier"));
        Inventory = FindFProperty<FStructProperty>(Parent, TEXT("StoredInventory"));
        if (!Editable(Inventory) || !Inventory->Struct || !Inventory->Struct->IsA<UUserDefinedStruct>() ||
            Inventory->Struct->GetPathName() !=
                TEXT("/Game/UnrealNet/Generated/Structs/UE_FInventoryState.UE_FInventoryState"))
        {
            Error = TEXT("Expected a saved UE_FInventoryState property.");
            return false;
        }
        const UScriptStruct* State = Inventory->Struct;
        const TCHAR* DisplayName = bMigrated ? TEXT("FStoredBag") : TEXT("FInventoryState");
        if (!State->GetMetaData(TEXT("DisplayName")).Equals(DisplayName, ESearchCase::CaseSensitive) ||
            Member<FProperty>(State, bMigrated ? TEXT("Tier") : TEXT("ValueTier")) ||
            Parent->FindPropertyByName(bMigrated ? TEXT("PickupIds") : TEXT("PickupEntryIds")))
        {
            Error = TEXT("Unexpected inventory display name or stale property after a rename or rollback.");
            return false;
        }
        Current = Member<FStructProperty>(State, TEXT("Current"));
        TierField = Member<FByteProperty>(State, bMigrated ? TEXT("ValueTier") : TEXT("Tier"));
        Source = Member<FObjectProperty>(State, TEXT("Source"));
        Asset = Member<FObjectProperty>(State, TEXT("Asset"));
        Nested = {Member<FMapProperty>(State, TEXT("Counts")), Member<FSetProperty>(State, TEXT("Flags"))};
        Independent = {FindFProperty<FMapProperty>(Parent, TEXT("ItemCounts")),
                       FindFProperty<FSetProperty>(Parent, TEXT("ItemFlags"))};
        if (!Editable(Current) || Current->Struct != Struct || !Editable(TierField) || !PickupTier ||
            TierField->Enum != PickupTier->Enum || !Editable(Asset) || Asset->PropertyClass != UObject::StaticClass() ||
            !Editable(Source) || Source->PropertyClass != AActor::StaticClass() || !Nested.Valid() ||
            !Independent.Valid())
        {
            Error = TEXT("Missing or invalid inventory struct, enum, reference, map or set.");
            return false;
        }
        Result = FindFProperty<FIntProperty>(Parent, TEXT("PropertyResult"));
        if (!Editable(Reward) || !Editable(Count) || !Editable(Weight) || !Editable(IsRare) || !Editable(Label) ||
            !Editable(Offset) || !Editable(Ids) || !Editable(PickupLabel) || !Editable(PickupOffset) ||
            !Editable(PickupIds) || !Editable(PickupSource) || !Editable(PickupAsset) || !Editable(PickupTier) ||
            !Result || !PickupTier->Enum || PickupTier->Enum->GetName() != TEXT("UE_ELootTier") ||
            Offset->Struct != TBaseStructure<FVector>::Get() || PickupOffset->Struct != Offset->Struct ||
            !Ids->Inner->IsA<FIntProperty>() || !PickupIds->Inner->IsA<FIntProperty>() ||
            PickupSource->PropertyClass != AActor::StaticClass() ||
            PickupAsset->PropertyClass != UObject::StaticClass())
        {
            Error = TEXT("Missing, mistyped or non-editable pickup property or FItemStack member.");
            return false;
        }
        if (!ResolvePage(Parent))
        {
            Error = TEXT("Expected saved FLootPage with editable entries, keyed maps and object collections.");
            return false;
        }
        return true;
    }

    void SetStack(uint8* Stack, int32 Seed) const
    {
        Count->SetPropertyValue_InContainer(Stack, Seed);
        if (Legacy)
            Legacy->SetPropertyValue_InContainer(Stack, 10000 + Seed);
        Weight->SetPropertyValue_InContainer(Stack, Seed + 0.25f);
        IsRare->SetPropertyValue_InContainer(Stack, Seed % 2 != 0);
        Label->SetPropertyValue_InContainer(Stack, FString::Printf(TEXT("战利品✓%d"), Seed));
        *Offset->ContainerPtrToValuePtr<FVector>(Stack) = FVector(Seed + 0.5, -2.25, 3);
        *Ids->ContainerPtrToValuePtr<TArray<int32>>(Stack) = {Seed, -7, MAX_int32};
    }

    bool MatchesStack(const uint8* Stack, int32 Expected) const
    {
        return Count->GetPropertyValue_InContainer(Stack) == Expected &&
               (!Bonus || Bonus->GetPropertyValue_InContainer(Stack) == 0) &&
               (!History || History->ContainerPtrToValuePtr<TArray<int32>>(Stack)->IsEmpty()) &&
               Weight->GetPropertyValue_InContainer(Stack) == Expected + 0.25f &&
               IsRare->GetPropertyValue_InContainer(Stack) == (Expected % 2 != 0) &&
               Label->GetPropertyValue_InContainer(Stack) == FString::Printf(TEXT("战利品✓%d"), Expected) &&
               *Offset->ContainerPtrToValuePtr<FVector>(Stack) == FVector(Expected + 0.5, -2.25, 3) &&
               *Ids->ContainerPtrToValuePtr<TArray<int32>>(Stack) == TArray<int32>{Expected, -7, MAX_int32};
    }

    void SetPage(AActor* Actor, int32 Seed) const
    {
        uint8* Data = Page->ContainerPtrToValuePtr<uint8>(Actor);
        FScriptArrayHelper Items(Entries, Entries->ContainerPtrToValuePtr<void>(Data));
        Items.Resize(2);
        SetStack(Items.GetRawPtr(0), 200 + Seed);
        SetStack(Items.GetRawPtr(1), -Seed);
        auto SetIndex = [&](const FMapProperty* Map, void* Address, auto A, auto B, int32 First, int32 Second)
        {
            FScriptMapHelper Values(Map, Address);
            Values.EmptyValues();
            SetStack(static_cast<uint8*>(Values.FindOrAdd(&A)), First);
            SetStack(static_cast<uint8*>(Values.FindOrAdd(&B)), Second);
        };
        SetIndex(Indexed, Indexed->ContainerPtrToValuePtr<void>(Data), -7, 42, 300 + Seed, -300 - Seed);
        FScriptMapHelper StockValues(Stocks, Stocks->ContainerPtrToValuePtr<void>(Data));
        StockValues.EmptyValues();
        for (int32 Key : {-7, 42})
        {
            uint8* Stock = static_cast<uint8*>(StockValues.FindOrAdd(&Key));
            const int32 Value = Key == -7 ? 600 + Seed : -600 - Seed;
            SetStack(Current->ContainerPtrToValuePtr<uint8>(Stock), Value);
            Nested.Set(Stock, Value);
        }
        SetIndex(ById, ById->ContainerPtrToValuePtr<void>(Actor), -7, 42, 400 + Seed, -400 - Seed);
        SetIndex(ByTier, ByTier->ContainerPtrToValuePtr<void>(Actor), uint8(1), uint8(2), 500 + Seed, -Seed);
        FScriptMapHelper Values(Scores, Scores->ContainerPtrToValuePtr<void>(Actor));
        Values.EmptyValues();
        const FString Gold(TEXT("金币✓")), Chest(TEXT("宝箱📦"));
        const int32 Negative = -Seed;
        Values.AddPair(&Gold, &Seed);
        Values.AddPair(&Chest, &Negative);
    }

    bool CheckPage(AActor* Actor, int32 N, bool bLinked) const
    {
        const uint8* Data = Page->ContainerPtrToValuePtr<uint8>(Actor);
        FScriptArrayHelper Items(Entries, Entries->ContainerPtrToValuePtr<void>(Data));
        auto MatchesIndex = [&](const FMapProperty* Map, const void* Address, auto A, auto B, int32 First, int32 Second)
        {
            FScriptMapHelper Values(Map, Address);
            const uint8* X = Values.FindValueFromHash(&A);
            const uint8* Y = Values.FindValueFromHash(&B);
            return Values.Num() == 2 && X && Y && MatchesStack(X, First) && MatchesStack(Y, Second);
        };
        FScriptMapHelper StockValues(Stocks, Stocks->ContainerPtrToValuePtr<void>(Data));
        for (int32 Key : {-7, 42})
        {
            const uint8* Stock = StockValues.FindValueFromHash(&Key);
            const int32 Expected = Key == -7 ? 600 + N : -600 - N;
            if (StockValues.Num() != 2 || !Stock || !MatchesStack(Current->ContainerPtrToValuePtr<uint8>(Stock), Expected) ||
                !Nested.Matches(Stock, Expected))
                return false;
        }
        FScriptMapHelper Values(Scores, Scores->ContainerPtrToValuePtr<void>(Actor));
        const FString Gold(TEXT("金币✓")), Chest(TEXT("宝箱📦"));
        const auto* A = Values.FindValueFromHash(&Gold);
        const auto* B = Values.FindValueFromHash(&Chest);
        const auto* Value = CastFieldChecked<FIntProperty>(Scores->ValueProp);
        if (Items.Num() != 2 || !MatchesStack(Items.GetRawPtr(0), 200 + N) || !MatchesStack(Items.GetRawPtr(1), -N) ||
            !MatchesIndex(Indexed, Indexed->ContainerPtrToValuePtr<void>(Data), -7, 42, 300 + N, -300 - N) ||
            !MatchesIndex(ById, ById->ContainerPtrToValuePtr<void>(Actor), -7, 42, 400 + N, -400 - N) ||
            !MatchesIndex(ByTier, ByTier->ContainerPtrToValuePtr<void>(Actor), uint8(1), uint8(2), 500 + N, -N) ||
            Values.Num() != 2 || !A || !B || Value->GetPropertyValue(A) != N || Value->GetPropertyValue(B) != -N)
            return false;
        FScriptArrayHelper Objects(Assets, Assets->ContainerPtrToValuePtr<void>(Actor));
        FScriptSetHelper Actors(Sources, Sources->ContainerPtrToValuePtr<void>(Actor));
        FScriptMapHelper Named(Links, Links->ContainerPtrToValuePtr<void>(Actor));
        if (!bLinked)
            return Objects.Num() == 0 && Actors.Num() == 0 && Named.Num() == 0;
        const auto* Object = CastFieldChecked<FObjectProperty>(Assets->Inner);
        const auto* Link = CastFieldChecked<FObjectProperty>(Links->ValueProp);
        const FString WorldKey(TEXT("关卡")), NullKey(TEXT("空值"));
        const uint8* World = Named.FindValueFromHash(&WorldKey);
        const uint8* Empty = Named.FindValueFromHash(&NullKey);
        const TObjectPtr<AActor> Self = Actor, Null = nullptr;
        return Objects.Num() == 2 && Object->GetObjectPropertyValue(Objects.GetRawPtr(0)) == Actor->GetLevel() &&
               !Object->GetObjectPropertyValue(Objects.GetRawPtr(1)) && Actors.Num() == 2 &&
               Actors.FindElementIndex(&Self) != INDEX_NONE && Actors.FindElementIndex(&Null) != INDEX_NONE &&
               Named.Num() == 2 && World && Empty && Link->GetObjectPropertyValue(World) == Actor->GetLevel() &&
               !Link->GetObjectPropertyValue(Empty);
    }

    void Set(AActor* Actor, int32 Seed) const
    {
        Actor->Modify();
        SetStack(Reward->ContainerPtrToValuePtr<uint8>(Actor), Seed);
        FScriptArrayHelper Bag(Backpack, Backpack->ContainerPtrToValuePtr<void>(Actor));
        Bag.Resize(2);
        SetStack(Bag.GetRawPtr(0), Seed);
        SetStack(Bag.GetRawPtr(1), -Seed);
        uint8* State = Inventory->ContainerPtrToValuePtr<uint8>(Actor);
        SetStack(Current->ContainerPtrToValuePtr<uint8>(State), 100 + Seed);
        TierField->SetPropertyValue_InContainer(State, 2);
        Nested.Set(State, Seed);
        Independent.Set(Actor, Seed + 10);
        SetPage(Actor, Seed);
        PickupLabel->SetPropertyValue_InContainer(Actor, FString::Printf(TEXT("背包📦%d"), Seed));
        *PickupOffset->ContainerPtrToValuePtr<FVector>(Actor) = FVector(16777217.125, Seed, -2.5);
        *PickupIds->ContainerPtrToValuePtr<TArray<int32>>(Actor) = {-Seed, 0, 42};
        PickupTier->SetPropertyValue_InContainer(Actor, 2);
    }

    bool Check(AActor* Actor, int32 Expected, int32 Step, FString& Error) const
    {
        const uint8* Stack = Reward->ContainerPtrToValuePtr<uint8>(Actor);
        const bool bLinked = Step == 1 || Step == 3;
        if (!CheckPage(Actor, Expected, bLinked))
        {
            Error =
                FString::Printf(TEXT("%s lost loot page or object collections at step %d."), *Actor->GetName(), Step);
            return false;
        }
        const uint8 Tier = PickupTier->GetPropertyValue_InContainer(Actor);
        const uint8* State = Inventory->ContainerPtrToValuePtr<uint8>(Actor);
        if (!MatchesStack(Current->ContainerPtrToValuePtr<uint8>(State), 100 + Expected) ||
            TierField->GetPropertyValue_InContainer(State) != (bLinked ? 1 : 2) ||
            Source->GetObjectPropertyValue_InContainer(State) != (bLinked ? Actor : nullptr) ||
            Asset->GetObjectPropertyValue_InContainer(State) != (bLinked ? Actor->GetLevel() : nullptr) ||
            !Nested.Matches(State, Expected) || !Independent.Matches(Actor, Expected + 10))
        {
            Error = FString::Printf(TEXT("%s lost inventory data at step %d."), *Actor->GetName(), Step);
            return false;
        }
        if (!MatchesStack(Stack, Expected))
        {
            Error = FString::Printf(TEXT("%s lost FItemStack data at step %d, expected count %d, got %d."),
                                    *Actor->GetName(), Step, Expected, Count->GetPropertyValue_InContainer(Stack));
            return false;
        }
        FScriptArrayHelper Bag(Backpack, Backpack->ContainerPtrToValuePtr<void>(Actor));
        if (Bag.Num() != (bLinked ? 3 : 2) || !MatchesStack(Bag.GetRawPtr(0), Expected) ||
            !MatchesStack(Bag.GetRawPtr(1), -Expected) || (bLinked && !MatchesStack(Bag.GetRawPtr(2), Expected + 100)))
        {
            Error = FString::Printf(TEXT("%s lost Backpack contents at step %d, got %d stacks."), *Actor->GetName(),
                                    Step, Bag.Num());
            return false;
        }
        if (PickupLabel->GetPropertyValue_InContainer(Actor) != FString::Printf(TEXT("背包📦%d"), Expected) ||
            *PickupOffset->ContainerPtrToValuePtr<FVector>(Actor) != FVector(16777217.125, Expected, -2.5) ||
            *PickupIds->ContainerPtrToValuePtr<TArray<int32>>(Actor) != TArray<int32>{-Expected, 0, 42} ||
            PickupSource->GetObjectPropertyValue_InContainer(Actor) != (bLinked ? Actor : nullptr) ||
            PickupAsset->GetObjectPropertyValue_InContainer(Actor) != (bLinked ? Actor->GetLevel() : nullptr) ||
            Tier != (bLinked ? 1u : 2u) || Result->GetPropertyValue_InContainer(Actor) != (Step ? Expected : 0))
        {
            Error = FString::Printf(TEXT("%s lost pickup properties at step %d, PropertyResult=%d."), *Actor->GetName(),
                                    Step, Result->GetPropertyValue_InContainer(Actor));
            return false;
        }
        return true;
    }

    bool CheckCall(AActor* Actor, int32 Revision, FString& Error) const
    {
        UFunction* Function = Actor->GetClass()->FindFunctionByName(TEXT("InspectStack"));
        if (!Function || Function->NumParms != 5)
        {
            Error = TEXT("Expected four InspectStack parameters and a return value.");
            return false;
        }
        const auto* Sample = FindFProperty<FStructProperty>(Function, TEXT("Sample"));
        const auto* Batch = FindFProperty<FArrayProperty>(Function, TEXT("Batch"));
        const auto* Carried = FindFProperty<FStructProperty>(Function, TEXT("Carried"));
        const auto* Copies = FindFProperty<FArrayProperty>(Function, TEXT("Copies"));
        const auto* Output = CastField<FStructProperty>(Function->GetReturnProperty());
        if (!Sample || !Carried || !Output || Sample->Struct != Reward->Struct || Carried->Struct != Reward->Struct ||
            Output->Struct != Reward->Struct || !StackArray(Batch) || !StackArray(Copies) ||
            Sample->HasAnyPropertyFlags(CPF_OutParm) ||
            !Carried->HasAllPropertyFlags(CPF_OutParm | CPF_ReferenceParm) ||
            !Copies->HasAllPropertyFlags(CPF_OutParm) || Copies->HasAnyPropertyFlags(CPF_ConstParm))
        {
            Error = TEXT("Invalid InspectStack struct or array pin type/direction.");
            return false;
        }
        FStructOnScope Parameters(Function);
        uint8* Data = Parameters.GetStructMemory();
        SetStack(Sample->ContainerPtrToValuePtr<uint8>(Data), 19);
        SetStack(Carried->ContainerPtrToValuePtr<uint8>(Data), 34);
        FScriptArrayHelper Input(Batch, Batch->ContainerPtrToValuePtr<void>(Data));
        Input.Resize(2);
        SetStack(Input.GetRawPtr(0), 18);
        SetStack(Input.GetRawPtr(1), -20);
        Actor->ProcessEvent(Function, Data);
        FScriptArrayHelper Returned(Copies, Copies->ContainerPtrToValuePtr<void>(Data));
        if (!MatchesStack(Output->ContainerPtrToValuePtr<uint8>(Data), 19 + Revision) ||
            !MatchesStack(Carried->ContainerPtrToValuePtr<uint8>(Data), 19) || Returned.Num() != 3 ||
            !MatchesStack(Returned.GetRawPtr(0), 34) || !MatchesStack(Returned.GetRawPtr(1), 18) ||
            !MatchesStack(Returned.GetRawPtr(2), -20))
        {
            Error = FString::Printf(TEXT("%s.InspectStack V%d failed to return the original struct values."),
                                    *Actor->GetName(), Revision);
            return false;
        }
        return true;
    }
};

bool ForwardEvent(UClass* Parent, UBlueprint* Child, FName Name, FName TargetName, int32 Y, const TArray<FName>& Pins,
                  FString& Error)
{
    UEdGraph* Graph = FBlueprintEditorUtils::FindEventGraph(Child);
    UFunction* Capture = Parent->FindFunctionByName(TargetName);
    if (!Graph || !Capture || !K2::FunctionCanBePlacedAsEvent(Parent->FindFunctionByName(Name)) ||
        FBlueprintEditorUtils::FindOverrideForFunction(Child, Parent, Name))
    {
        Error = FString::Printf(TEXT("Expected a new %s event, %s and a child event graph."), *Name.ToString(),
                                *TargetName.ToString());
        return false;
    }
    Child->Modify();
    Graph->Modify();
    FGraphNodeCreator<UK2Node_Event> Source(*Graph);
    UK2Node_Event* Event = Source.CreateNode();
    Event->EventReference.SetExternalMember(Name, Parent);
    Event->bOverrideFunction = true;
    Event->NodePosY = Y;
    Source.Finalize();
    FGraphNodeCreator<UK2Node_CallFunction> Target(*Graph);
    UK2Node_CallFunction* Handler = Target.CreateNode();
    Handler->SetFromFunction(Capture);
    Handler->NodePosX = 448;
    Handler->NodePosY = Event->NodePosY;
    Target.Finalize();
    if (!Connect(Event, K2::PN_Then, Handler, K2::PN_Execute))
    {
        Error = TEXT("Could not connect the execution pin for ") + Name.ToString();
        return false;
    }
    for (const FName Pin : Pins)
    {
        if (!Connect(Event, Pin, Handler, Pin))
        {
            Error = FString::Printf(TEXT("Could not forward %s.%s."), *Name.ToString(), *Pin.ToString());
            return false;
        }
    }
    return true;
}
} // namespace

bool AddStackEvent(UClass* Parent, UBlueprint* Child, FString& Error)
{
    return ForwardEvent(Parent, Child, TEXT("OnStacks"), TEXT("CaptureStacks"), 2544, {TEXT("Sample"), TEXT("Batch")},
                        Error) &&
           ForwardEvent(Parent, Child, TEXT("OnInventory"), TEXT("CaptureInventory"), 2944,
                        {TEXT("Payload"), TEXT("Totals"), TEXT("Codes")}, Error) &&
           ForwardEvent(Parent, Child, TEXT("OnLootPage"), TEXT("CaptureLootPage"), 3392,
                        {TEXT("Page"), TEXT("Tiers"), TEXT("Scores"), TEXT("Actors")}, Error);
}

bool SetOverrides(UBlueprint* Child, AActor* BaseActor, AActor* ChildActor, FString& Error)
{
    FProperties Fields;
    if (!Fields.Resolve(BaseActor->GetClass(), false, Error))
        return false;
    Fields.Set(Child->GeneratedClass->GetDefaultObject<AActor>(), 5);
    FBlueprintEditorUtils::MarkBlueprintAsModified(Child);
    Fields.Set(BaseActor, 11);
    Fields.Set(ChildActor, 37);
    return UnrealNetStructArrayTest::Check(BaseActor, Error) &&
           UnrealNetLootPageTest::CheckInvalidMaps(BaseActor, Error) && Verify(BaseActor, ChildActor, 0, false, Error);
}

bool Verify(AActor* BaseActor, AActor* ChildActor, int32 Step, bool bMigrated, FString& Error)
{
    FProperties Fields;
    if (!Fields.Resolve(BaseActor->GetClass(), bMigrated, Error))
        return false;
    AActor* Defaults = BaseActor->GetClass()->GetDefaultObject<AActor>();
    const auto* Stack = Fields.Reward->ContainerPtrToValuePtr<uint8>(Defaults);
    if (Fields.Count->GetPropertyValue_InContainer(Stack) != 0 ||
        (Fields.Bonus && Fields.Bonus->GetPropertyValue_InContainer(Stack) != 0) ||
        (Fields.History && !Fields.History->ContainerPtrToValuePtr<TArray<int32>>(Stack)->IsEmpty()) ||
        FScriptArrayHelper(Fields.Backpack, Fields.Backpack->ContainerPtrToValuePtr<void>(Defaults)).Num() != 0)
    {
        Error = TEXT("The child default changed the parent Reward.");
        return false;
    }
    if (!Step && Fields.Legacy &&
        Fields.Legacy->GetPropertyValue_InContainer(Fields.Reward->ContainerPtrToValuePtr<uint8>(ChildActor)) != 10037)
    {
        Error = TEXT("Expected a nonzero Legacy value before removing the member.");
        return false;
    }
    constexpr int32 Increments[] = {0, 1, 3, 4};
    const int32 Revision = Step == 2 ? 2 : 1;
    return Fields.Check(ChildActor->GetClass()->GetDefaultObject<AActor>(), 5, 0, Error) &&
           Fields.Check(BaseActor, 11 + Increments[Step], Step, Error) &&
           Fields.Check(ChildActor, 37 + Increments[Step], Step, Error) &&
           (!Step || (Fields.CheckCall(BaseActor, Revision, Error) && Fields.CheckCall(ChildActor, Revision, Error)));
}
} // namespace UnrealNetPropertyTest

#endif
