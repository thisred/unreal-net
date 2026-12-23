#include "UnrealNetPropertyTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "StructUtils/UserDefinedStruct.h"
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

    private bool HasPickupState(int count, bool linked)
    {
        FItemStack stack = Reward;
        return stack.Count == count && stack.Weight == count + 0.25f && stack.IsRare == (count % 2 != 0) &&
            stack.Label == "战利品✓" + count && stack.Offset == new FVector(count + 0.5, -2.25, 3) &&
            stack.Ids is [var id, -7, int.MaxValue] && id == count &&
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
        PickupLabel = "背包📦" + stack.Count;
        PickupOffset = PickupOffset with { Y = stack.Count };
        PickupIds = [-stack.Count, 0, 42];
        PickupSource = linked ? null : this;
        PickupAsset = linked ? null : GetLevel();
        PickupTier = linked ? ELootTier.Epic : ELootTier.Rare;
        return HasPickupState(previous + GameEntry.Revision, !linked) ? stack.Count : -2;
    }

    private void ActivatePickup())CS");
    return Source.ReplaceInline(TEXT("[UClass]"), Declaration, ESearchCase::CaseSensitive) == 1 &&
           Source.ReplaceInline(TEXT("    private void ActivatePickup()"), Properties, ESearchCase::CaseSensitive) == 1;
}

namespace
{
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

struct FProperties
{
    const FStructProperty* Reward;
    const FStrProperty* PickupLabel;
    const FStructProperty* PickupOffset;
    const FArrayProperty* PickupIds;
    const FObjectProperty* PickupSource;
    const FObjectProperty* PickupAsset;
    const FByteProperty* PickupTier;
    const FIntProperty* Result;
    const FIntProperty* Count;
    const FFloatProperty* Weight;
    const FBoolProperty* IsRare;
    const FStrProperty* Label;
    const FStructProperty* Offset;
    const FArrayProperty* Ids;

    bool Resolve(UClass* Parent, FString& Error)
    {
        Reward = FindFProperty<FStructProperty>(Parent, TEXT("Reward"));
        if (!Reward || !Reward->Struct || !Reward->Struct->IsA<UUserDefinedStruct>() ||
            Reward->Struct->GetPathName() != TEXT("/Game/UnrealNet/Generated/Structs/UE_FItemStack.UE_FItemStack"))
        {
            Error = TEXT("Reward must reference the saved UE_FItemStack user-defined struct.");
            return false;
        }
        const UScriptStruct* Struct = Reward->Struct;
        Count = Member<FIntProperty>(Struct, TEXT("Count"));
        Weight = Member<FFloatProperty>(Struct, TEXT("Weight"));
        IsRare = Member<FBoolProperty>(Struct, TEXT("IsRare"));
        Label = Member<FStrProperty>(Struct, TEXT("Label"));
        Offset = Member<FStructProperty>(Struct, TEXT("Offset"));
        Ids = Member<FArrayProperty>(Struct, TEXT("Ids"));
        PickupLabel = FindFProperty<FStrProperty>(Parent, TEXT("PickupLabel"));
        PickupOffset = FindFProperty<FStructProperty>(Parent, TEXT("PickupOffset"));
        PickupIds = FindFProperty<FArrayProperty>(Parent, TEXT("PickupIds"));
        PickupSource = FindFProperty<FObjectProperty>(Parent, TEXT("PickupSource"));
        PickupAsset = FindFProperty<FObjectProperty>(Parent, TEXT("PickupAsset"));
        PickupTier = FindFProperty<FByteProperty>(Parent, TEXT("PickupTier"));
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
        return true;
    }

    void Set(AActor* Actor, int32 Seed) const
    {
        Actor->Modify();
        uint8* Stack = Reward->ContainerPtrToValuePtr<uint8>(Actor);
        Count->SetPropertyValue_InContainer(Stack, Seed);
        Weight->SetPropertyValue_InContainer(Stack, Seed + 0.25f);
        IsRare->SetPropertyValue_InContainer(Stack, Seed % 2 != 0);
        Label->SetPropertyValue_InContainer(Stack, FString::Printf(TEXT("战利品✓%d"), Seed));
        *Offset->ContainerPtrToValuePtr<FVector>(Stack) = FVector(Seed + 0.5, -2.25, 3);
        *Ids->ContainerPtrToValuePtr<TArray<int32>>(Stack) = {Seed, -7, MAX_int32};
        PickupLabel->SetPropertyValue_InContainer(Actor, FString::Printf(TEXT("背包📦%d"), Seed));
        *PickupOffset->ContainerPtrToValuePtr<FVector>(Actor) = FVector(16777217.125, Seed, -2.5);
        *PickupIds->ContainerPtrToValuePtr<TArray<int32>>(Actor) = {-Seed, 0, 42};
        PickupTier->SetPropertyValue_InContainer(Actor, 2);
    }

    bool Check(AActor* Actor, int32 Expected, int32 Step, FString& Error) const
    {
        const uint8* Stack = Reward->ContainerPtrToValuePtr<uint8>(Actor);
        const bool bLinked = Step == 1 || Step == 3;
        const uint8 Tier = PickupTier->GetPropertyValue_InContainer(Actor);
        if (Count->GetPropertyValue_InContainer(Stack) != Expected ||
            Weight->GetPropertyValue_InContainer(Stack) != Expected + 0.25f ||
            IsRare->GetPropertyValue_InContainer(Stack) != (Expected % 2 != 0) ||
            Label->GetPropertyValue_InContainer(Stack) != FString::Printf(TEXT("战利品✓%d"), Expected) ||
            *Offset->ContainerPtrToValuePtr<FVector>(Stack) != FVector(Expected + 0.5, -2.25, 3) ||
            *Ids->ContainerPtrToValuePtr<TArray<int32>>(Stack) != TArray<int32>{Expected, -7, MAX_int32})
        {
            Error = FString::Printf(TEXT("%s lost FItemStack data at step %d, expected count %d, got %d."),
                                    *Actor->GetName(), Step, Expected, Count->GetPropertyValue_InContainer(Stack));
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
};
} // namespace

bool SetOverrides(UBlueprint* Child, AActor* BaseActor, AActor* ChildActor, FString& Error)
{
    FProperties Fields;
    if (!Fields.Resolve(BaseActor->GetClass(), Error))
        return false;
    Fields.Set(Child->GeneratedClass->GetDefaultObject<AActor>(), 5);
    FBlueprintEditorUtils::MarkBlueprintAsModified(Child);
    Fields.Set(BaseActor, 11);
    Fields.Set(ChildActor, 37);
    return Verify(BaseActor, ChildActor, 0, Error);
}

bool Verify(AActor* BaseActor, AActor* ChildActor, int32 Step, FString& Error)
{
    FProperties Fields;
    if (!Fields.Resolve(BaseActor->GetClass(), Error))
        return false;
    AActor* Defaults = BaseActor->GetClass()->GetDefaultObject<AActor>();
    const auto* Stack = Fields.Reward->ContainerPtrToValuePtr<uint8>(Defaults);
    if (Fields.Count->GetPropertyValue_InContainer(Stack) != 0)
    {
        Error = TEXT("The child default changed the parent Reward.");
        return false;
    }
    constexpr int32 Increments[] = {0, 1, 3, 4};
    return Fields.Check(ChildActor->GetClass()->GetDefaultObject<AActor>(), 5, 0, Error) &&
           Fields.Check(BaseActor, 11 + Increments[Step], Step, Error) &&
           Fields.Check(ChildActor, 37 + Increments[Step], Step, Error);
}
} // namespace UnrealNetPropertyTest

#endif
