#include "OrbitScriptBuffer.h"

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
    if (Op == EOperation::Count)
        return Input.IsEmpty() ? WriteCount(Set.Num(), Data) : -4;
    if (Op == EOperation::Get || Op == EOperation::Upsert)
        return -2;

    FOrbitPendingValue Item(Property->ElementProp);
    if (!Decode(Item.Field, Input, Item.Address))
        return -4;
    const int32 Index = Set.FindElementIndexFromHash(Item.Address);
    if (Op == EOperation::Update)
    {
        // Changing a key in place would invalidate the hash table.
        FOrbitPendingValue Replacement(Item.Field);
        if (!Decode(Item.Field, Input, Replacement.Address) || !Input.IsEmpty())
            return -4;
        if (Index == INDEX_NONE || Set.FindElementIndexFromHash(Replacement.Address) != INDEX_NONE)
            return 0;
        Set.RemoveAt(Index);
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
        Set.RemoveAt(Index);
    return 1;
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
        if (Input.Num() < 5 || Input[0] != 6)
            return -4;
        FMemory::Memcpy(&Index, Input.GetData() + 1, sizeof(Index));
        Input.RightChopInline(5);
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
}

int32 FOrbitScriptBuffer::TransferElement(const FProperty* Property, void* Value, void* Data, int32 Count, bool bWrite)
{
    using namespace OrbitElements;
    if (!IsInGameThread() || !Property || Property->ArrayDim != 1 || !Value || !Data || Count != MaxBytes ||
        (bWrite && Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly)))
        return -2;
    int32 Header[2];
    FMemory::Memcpy(Header, Data, HeaderSize);
    const EOperation Op = static_cast<EOperation>(Header[0]);
    if (Op < EOperation::Count || Op > EOperation::Upsert || bWrite != (Op >= EOperation::Add))
        return -2;
    if (Header[1] < 0 || Header[1] > Count - HeaderSize)
        return -4;
    const TConstArrayView<uint8> Input(static_cast<const uint8*>(Data) + HeaderSize, Header[1]);
    if (const auto* Map = CastField<FMapProperty>(Property))
        return MapOperation(Map, Value, Op, Input, Data);
    if (const auto* Set = CastField<FSetProperty>(Property))
        return SetOperation(Set, Value, Op, Input, Data);
    if (const auto* Array = CastField<FArrayProperty>(Property))
        return ArrayOperation(Array, Value, Op, Input, Data);
    return -2;
}
