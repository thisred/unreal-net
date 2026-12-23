#pragma once

#include "GameFramework/Actor.h"
#include "OrbitCallFrame.h"
#include "OrbitScriptBuffer.h"
#include "UObject/UnrealType.h"

namespace UnrealNetStructArrayTest
{
inline bool CheckInventory(AActor* Actor)
{
    const auto* Field = FindFProperty<FStructProperty>(Actor->GetClass(), TEXT("StoredInventory"));
    if (!Field || !Field->Struct)
        return false;
    void* Value = Field->ContainerPtrToValuePtr<void>(Actor);
    TArray<uint8> Original;
    if (!FOrbitScriptBuffer::EncodeStruct(Field->Struct, false, Value, Original) || Original.Num() < 24 ||
        Original[9] != 12 || Original.Last(1) != 5)
        return false;

    // The last field is Tier. An invalid ordinal must also roll back a change to the first map entry.
    TArray<uint8> Bad = Original;
    Bad[18] ^= 1;
    Bad.Last() = MAX_uint8;
    TArray<uint8> After;
    if (FOrbitScriptBuffer::DecodeStruct(Field->Struct, false, Bad, Value) ||
        !FOrbitScriptBuffer::EncodeStruct(Field->Struct, false, Value, After) || After != Original)
        return false;

    TMap<int32, int32> Counts{{7, 12}};
    TSet<int32> Flags{7};
    int32 DuplicateKeys[]{2, 1, 10, 1, 20};
    int32 Descending[]{2, 9, -4};
    int32 Truncated[]{MAX_int32, 1};
    return FOrbitScriptBuffer::Transfer(Counts, 12, DuplicateKeys, sizeof(DuplicateKeys), true) < 0 &&
           FOrbitScriptBuffer::Transfer(Flags, 13, Descending, sizeof(Descending), true) < 0 &&
           FOrbitScriptBuffer::Transfer(Counts, 12, Truncated, sizeof(Truncated), true) < 0 &&
           FOrbitScriptBuffer::Transfer(Flags, 13, Truncated, sizeof(Truncated), true) < 0 && Counts.Num() == 1 &&
           Counts.FindRef(7) == 12 && Flags.Num() == 1 && Flags.Contains(7);
}

inline bool Check(AActor* Actor, FString& Error)
{
    if (!CheckInventory(Actor))
    {
        Error = TEXT("Invalid inventory data was accepted or modified a live value.");
        return false;
    }
    const auto* Array = FindFProperty<FArrayProperty>(Actor->GetClass(), TEXT("Backpack"));
    const auto* Item = Array ? CastField<FStructProperty>(Array->Inner) : nullptr;
    UScriptStruct* Type = Item ? Item->Struct.Get() : nullptr;
    void* Address = Array ? Array->ContainerPtrToValuePtr<void>(Actor) : nullptr;
    TArray<uint8> Original;
    if (!FOrbitScriptBuffer::EncodeStruct(Type, true, Address, Original) || Original.Num() < 13)
    {
        Error = TEXT("Could not encode the Backpack fixture.");
        return false;
    }

    auto Reject = [&](TArray<uint8> Packet)
    {
        TArray<uint8> Current;
        return FOrbitScriptBuffer::TransferStructArray(Type, Address, 11, Packet.GetData(), Packet.Num(), true) < 0 &&
               FOrbitScriptBuffer::EncodeStruct(Type, true, Address, Current) && Current == Original;
    };
    // Count is the first field. A different first element must not leak through a malformed second element.
    TArray<uint8> Broken = Original;
    Broken[9] ^= 1;
    Broken.Pop();
    if (!Reject(Broken))
    {
        Error = TEXT("A truncated second element changed the first Backpack item.");
        return false;
    }
    Broken = Original;
    Broken[4] ^= 1;
    TArray<uint8> Trailing = Original;
    Trailing.Add(0);
    if (!Reject(Broken) || !Reject(Trailing) || !Reject({255, 255, 255, 127}) || !Reject({255, 255, 255, 255}))
    {
        Error = TEXT("A malformed Backpack count or length was accepted.");
        return false;
    }

    FOrbitCallFrame Frame;
    if (!Frame.PutStruct(0, Type, true, Address) || Frame.GetStruct(0, Type, false, Address) ||
        Frame.GetStruct(0, TBaseStructure<FVector>::Get(), true, Address) ||
        Frame.Transfer(0, 10, nullptr, 0, false) >= 0 || Frame.Transfer(0, 11, nullptr, 0, false) != Original.Num())
    {
        Error = TEXT("Struct argument type or length validation failed.");
        return false;
    }
    return true;
}
}
