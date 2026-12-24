#include "OrbitScriptBuffer.h"

#include "Components/ActorComponent.h"
#include "OrbitElementCodec.h"

namespace OrbitElements
{
// ScriptElements.cs shares this in/out buffer. A request contains two little-endian int32s
// (operation and body length) followed by tagged fields. Replies replace it only after decoding.
enum class EOperation : int32
{
    Count = 1,
    Contains,
    Get,
    Add,
    Update,
    Remove,
    Upsert
};

constexpr int32 HeaderSize = 2 * sizeof(int32);
constexpr int32 MaxItems = 65536;

int32 WriteCount(int32 Count, void* Data)
{
    auto* Bytes = static_cast<uint8*>(Data);
    Bytes[0] = 6;
    FMemory::Memcpy(Bytes + 1, &Count, sizeof(Count));
    return 1 + sizeof(Count);
}

int32 MapOperation(const FMapProperty* Property, void* Address, EOperation Op, TConstArrayView<uint8> Input, void* Data)
{
    FScriptMapHelper Map(Property, Address);
    if (Op == EOperation::Count)
        return Input.IsEmpty() ? WriteCount(Map.Num(), Data) : -4;

    FOrbitPendingValue Key(Property->KeyProp);
    if (!Decode(Key.Field, Input, Key.Address))
        return -4;
    const int32 Index = Map.FindMapPairIndexFromHash(Key.Address);
    const bool bExists = Index != INDEX_NONE;
    if (Op == EOperation::Contains || Op == EOperation::Get || Op == EOperation::Remove)
    {
        if (!Input.IsEmpty())
            return -4;
        if (!bExists)
            return 0;
        if (Op == EOperation::Get)
            return Encode(Property->ValueProp, Map.GetValuePtr(Index), Data);
        if (Op == EOperation::Remove)
            Map.RemoveAt(Index);
        return 1;
    }

    FOrbitPendingValue Pending(Property->ValueProp);
    if (!Decode(Pending.Field, Input, Pending.Address) || !Input.IsEmpty())
        return -4;
    if ((Op == EOperation::Add && bExists) || (Op == EOperation::Update && !bExists))
        return 0;
    if (bExists)
        Pending.Field->CopySingleValue(Map.GetValuePtr(Index), Pending.Address);
    else
    {
        const bool bIntMap = Key.Field->IsA<FIntProperty>() && Pending.Field->IsA<FIntProperty>();
        if (Map.Num() >= (bIntMap ? (MaxBytes - 4) / 8 : MaxItems))
            return -4;
        Map.AddPair(Key.Address, Pending.Address);
    }
    return 1;
}

int32 SetOperation(const FSetProperty* Property, void* Address, EOperation Op, TConstArrayView<uint8> Input, void* Data)
{
    FScriptSetHelper Set(Property, Address);
    const auto* Object = CastField<FObjectProperty>(Property->ElementProp);
    const bool bComponents = Object && FOrbitScriptBuffer::IsManagedComponentClass(Object->PropertyClass);
    // Several destroyed instances and an explicit nullptr all read as the same C# null.
    // Scan only for a component count or a null key. Live keys still use UE's hash table.
    auto IsMissing = [Object](const void* Element)
    {
        return !FOrbitScriptBuffer::IsLiveComponent(Cast<UActorComponent>(Object->GetObjectPropertyValue(Element)));
    };
    if (Op == EOperation::Count)
    {
        if (!Input.IsEmpty()) return -4;
        int32 Count = Set.Num();
        if (bComponents)
        {
            int32 Missing = 0;
            for (auto It = Set.CreateIterator(); It; ++It)
                if (IsMissing(Set.GetElementPtr(It))) ++Missing;
            if (Missing > 1) Count -= Missing - 1;
        }
        return WriteCount(Count, Data);
    }
    if (Op == EOperation::Get || Op == EOperation::Upsert)
        return -2;

    FOrbitPendingValue Item(Property->ElementProp);
    if (!Decode(Item.Field, Input, Item.Address))
        return -4;
    auto FindIndex = [&](const void* Key) -> int32
    {
        if (bComponents && !Object->GetObjectPropertyValue(Key))
        {
            for (auto It = Set.CreateIterator(); It; ++It)
                if (IsMissing(Set.GetElementPtr(It))) return It.GetInternalIndex();
            return INDEX_NONE;
        }
        return Set.FindElementIndexFromHash(Key);
    };
    const int32 Index = FindIndex(Item.Address);
    auto RemoveItem = [&]
    {
        if (!bComponents || Object->GetObjectPropertyValue(Item.Address))
        {
            Set.RemoveAt(Index);
            return;
        }
        // GC may already have cleared individual pointers without rebuilding their hashes.
        // Remove every equivalent entry at once, after validating any replacement.
        FOrbitPendingValue Pending(Property);
        FScriptSetHelper Live(Property, Pending.Address);
        for (auto It = Set.CreateIterator(); It; ++It)
        {
            const void* Element = Set.GetElementPtr(It);
            if (!IsMissing(Element)) Live.AddElement(Element);
        }
        Set.EmptyElements();
        Set.MoveAssign(Pending.Address);
    };
    if (Op == EOperation::Update)
    {
        // Changing a key in place would invalidate the hash table.
        FOrbitPendingValue Replacement(Item.Field);
        if (!Decode(Item.Field, Input, Replacement.Address) || !Input.IsEmpty())
            return -4;
        if (Index == INDEX_NONE || FindIndex(Replacement.Address) != INDEX_NONE)
            return 0;
        RemoveItem();
        Set.AddElement(Replacement.Address);
        return 1;
    }
    if (!Input.IsEmpty())
        return -4;
    if (Op == EOperation::Add)
    {
        if (Index != INDEX_NONE)
            return 0;
        if (Set.Num() >= (Item.Field->IsA<FIntProperty>() ? (MaxBytes - 4) / 4 : MaxItems))
            return -4;
        Set.AddElement(Item.Address);
        return 1;
    }
    if (Index == INDEX_NONE)
        return 0;
    if (Op == EOperation::Remove)
        RemoveItem();
    return 1;
}

bool ReadIndex(TConstArrayView<uint8>& Input, int32& Index)
{
    if (Input.Num() < 5 || Input[0] != 6)
        return false;
    FMemory::Memcpy(&Index, Input.GetData() + 1, sizeof(Index));
    Input.RightChopInline(5);
    return true;
}

int32 ArrayOperation(const FArrayProperty* Property, void* Address, EOperation Op, TConstArrayView<uint8> Input,
                     void* Data)
{
    FScriptArrayHelper Array(Property, Address);
    if (Op == EOperation::Count)
        return Input.IsEmpty() ? WriteCount(Array.Num(), Data) : -4;
    if (Op == EOperation::Contains || Op == EOperation::Upsert)
        return -2;
    int32 Index = 0;
    if (Op != EOperation::Add)
    {
        if (!ReadIndex(Input, Index))
            return -4;
        if (Op != EOperation::Update && !Input.IsEmpty())
            return -4;
        if (!Array.IsValidIndex(Index))
            return 0;
        if (Op == EOperation::Get)
            return Encode(Property->Inner, Array.GetRawPtr(Index), Data);
        if (Op == EOperation::Remove)
        {
            Array.RemoveValues(Index);
            return 1;
        }
    }
    FOrbitPendingValue Item(Property->Inner);
    if (!Decode(Item.Field, Input, Item.Address) || !Input.IsEmpty())
        return -4;
    if (Op == EOperation::Add)
    {
        if (Array.Num() >= MaxItems)
            return -4;
        Index = Array.AddValue();
    }
    Item.Field->CopySingleValue(Array.GetRawPtr(Index), Item.Address);
    return 1;
}

// Kind 16 prefixes the leaf arguments with a step count, then (1, ordinal) or (2, tagged index/key).
// Resolve against the current values on every call. Neither array storage nor reflected fields survive replacement.
int32 ResolvePath(const FProperty*& Field, void*& Value, TConstArrayView<uint8>& Input, bool bWrite)
{
    if (Input.IsEmpty() || Input[0] == 0 || Input[0] > 32)
        return -4;
    const int32 Steps = Input[0];
    Input.RightChopInline(1);
    int32 Depth = 0;
    for (int32 Step = 0; Step < Steps; ++Step)
    {
        if (Input.IsEmpty())
            return -4;
        const uint8 Tag = Input[0];
        Input.RightChopInline(1);
        if (Tag == 1)
        {
            const auto* Struct = CastField<FStructProperty>(Field);
            if (!Struct || !Struct->Struct || ++Depth > 16 || Input.Num() < 4)
                return -4;
            int32 Ordinal;
            FMemory::Memcpy(&Ordinal, Input.GetData(), sizeof(Ordinal));
            Input.RightChopInline(4);
            Field = MemberAt(Struct->Struct, Ordinal);
            if (!Field)
                return -4;
            Value = Field->ContainerPtrToValuePtr<void>(static_cast<uint8*>(Value));
        }
        else if (Tag == 2)
        {
            if (const auto* Array = CastField<FArrayProperty>(Field))
            {
                int32 Index;
                if (!Array->Inner->IsA<FStructProperty>() || !ReadIndex(Input, Index))
                    return -4;
                FScriptArrayHelper Items(Array, Value);
                if (!Items.IsValidIndex(Index))
                    return -5;
                Field = Array->Inner;
                Value = Items.GetRawPtr(Index);
            }
            else if (const auto* Map = CastField<FMapProperty>(Field))
            {
                if (!Map->ValueProp->IsA<FStructProperty>())
                    return -4;
                FOrbitPendingValue Key(Map->KeyProp);
                if (!Decode(Key.Field, Input, Key.Address))
                    return -4;
                Value = FScriptMapHelper(Map, Value).FindValueFromHash(Key.Address);
                if (!Value)
                    return -5;
                Field = Map->ValueProp;
            }
            else
                return -4;
        }
        else
            return -4;
        if (Field->ArrayDim != 1 || (bWrite && Field->HasAnyPropertyFlags(CPF_BlueprintReadOnly)))
            return -2;
    }
    return 0;
}

int32 Transfer(const FProperty* Property, void* Value, void* Data, int32 Count, bool bWrite, bool bNested,
               bool bInstanceOnly = false)
{
    if (!IsInGameThread() || !Property || Property->ArrayDim != 1 || !Value || !Data || Count != MaxBytes)
        return -2;
    // A generated VisibleInstanceOnly or replicated slot can have only a C# setter.
    // Only that root can opt in. ResolvePath still enforces nested member permissions.
    if (bWrite && Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly) &&
        !(bInstanceOnly && (Property->HasAllPropertyFlags(CPF_DisableEditOnTemplate | CPF_EditConst) ||
                            Property->HasAnyPropertyFlags(CPF_Net))))
        return -2;
    int32 Header[2];
    FMemory::Memcpy(Header, Data, HeaderSize);
    const EOperation Op = static_cast<EOperation>(Header[0]);
    if (Op < EOperation::Count || Op > EOperation::Upsert || bWrite != (Op >= EOperation::Add))
        return -2;
    if (Header[1] < 0 || Header[1] > Count - HeaderSize)
        return -4;
    TConstArrayView<uint8> Input(static_cast<const uint8*>(Data) + HeaderSize, Header[1]);
    if (bNested)
    {
        const int32 Result = ResolvePath(Property, Value, Input, bWrite);
        if (Result != 0)
            return Result;
    }
    if (const auto* Map = CastField<FMapProperty>(Property))
        return MapOperation(Map, Value, Op, Input, Data);
    if (const auto* Set = CastField<FSetProperty>(Property))
        return SetOperation(Set, Value, Op, Input, Data);
    if (const auto* Array = CastField<FArrayProperty>(Property))
        return ArrayOperation(Array, Value, Op, Input, Data);
    return -2;
}
}

int32 FOrbitScriptBuffer::TransferElement(const FProperty* Property, void* Value, void* Data, int32 Count, bool bWrite)
{
    return OrbitElements::Transfer(Property, Value, Data, Count, bWrite, false);
}

int32 FOrbitScriptBuffer::TransferNestedElement(const FProperty* Property, void* Value, void* Data, int32 Count,
                                                bool bWrite)
{
    return OrbitElements::Transfer(Property, Value, Data, Count, bWrite, true);
}

int32 FOrbitScriptBuffer::TransferInstanceElement(const FProperty* Property, void* Value, int32 Kind, void* Data,
                                                  int32 Count, bool bWrite)
{
    if (Kind != 15 && Kind != 16)
        return -2;
    return OrbitElements::Transfer(Property, Value, Data, Count, bWrite, Kind == 16, true);
}
