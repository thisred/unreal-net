#include "OrbitScriptBuffer.h"

#include "GameFramework/Actor.h"
#include "UObject/EnumProperty.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace
{
constexpr int32 MaxStructBytes = 65536;
static_assert(PLATFORM_LITTLE_ENDIAN && sizeof(TCHAR) == 2);

struct FOrbitMember
{
    FString Name;
    const FProperty* Field;
};

// ScriptStruct.cs sends fields in ordinal name order, independent of UE offsets, alignment and Blueprint GUIDs.
class FOrbitStructTransfer
{
    const uint8* Source;
    int32 Remaining;
    TArray<uint8> Encoded;

    bool Bytes(void* Address, int32 Size)
    {
        if (Size < 0 || Size > Remaining)
            return false;
        if (Size > 0)
        {
            if (Source)
            {
                FMemory::Memcpy(Address, Source, Size);
                Source += Size;
            }
            else
                Encoded.Append(static_cast<const uint8*>(Address), Size);
        }
        Remaining -= Size;
        return true;
    }

    bool Tag(uint8 Expected)
    {
        uint8 Actual = Expected;
        return Bytes(&Actual, 1) && Actual == Expected;
    }

    bool TransferString(FString& Value)
    {
        int32 Length = Value.Len();
        if (!Tag(1) || !Bytes(&Length, sizeof(Length)) || Length < 0 || Length > Remaining / int32(sizeof(TCHAR)))
            return false;
        if (Source)
        {
            TArray<TCHAR> Text;
            Text.SetNumUninitialized(Length);
            return Bytes(Text.GetData(), Length * sizeof(TCHAR)) &&
                   FOrbitScriptBuffer::Transfer(Value, 1, Text.GetData(), Length, true) == 0;
        }
        return FOrbitScriptBuffer::Transfer(Value, 1, nullptr, 0, false) == Length &&
               Bytes(Value.GetCharArray().GetData(), Length * sizeof(TCHAR));
    }

    bool TransferArray(TArray<int32>& Values)
    {
        int32 Length = Values.Num();
        if (!Tag(3) || !Bytes(&Length, sizeof(Length)) || Length < 0 || Length > Remaining / int32(sizeof(int32)))
            return false;
        if (Source)
            Values.SetNumUninitialized(Length);
        return Bytes(Values.GetData(), Length * sizeof(int32));
    }

    bool TransferEnum(const UEnum* Enum, const FNumericProperty* Number, void* Address)
    {
        if (!Enum || !Number || !Number->IsA<FByteProperty>() || !Tag(5))
            return false;
        // UHT keeps sparse byte values while Blueprint enums are renumbered. Both are emitted in ascending order.
        const int32 Index = Source ? 0 : Enum->GetIndexByValue(Number->GetUnsignedIntPropertyValue(Address));
        if (Index < 0 || Index >= MAX_uint8)
            return false;
        uint8 Ordinal = static_cast<uint8>(Index);
        if (!Bytes(&Ordinal, 1) || Ordinal >= Enum->NumEnums() - 1)
            return false;
        const int64 Raw = Enum->GetValueByIndex(Ordinal);
        if (Raw < 0 || Raw >= MAX_uint8)
            return false;
        if (Source)
            Number->SetIntPropertyValue(Address, static_cast<uint64>(Raw));
        return true;
    }

    template <typename T>
    bool TransferReference(const FObjectProperty* Field, uint8* Address, uint8 Kind)
    {
        TObjectPtr<T> Object = Source ? nullptr : Cast<T>(Field->GetObjectPropertyValue_InContainer(Address));
        uint64 Key = 0;
        if (!Tag(Kind))
            return false;
        if (!Source)
            return FOrbitScriptBuffer::Transfer(Object, Kind, &Key, 1, false) == 1 && Bytes(&Key, sizeof(Key));
        if (!Bytes(&Key, sizeof(Key)) || FOrbitScriptBuffer::Transfer(Object, Kind, &Key, 1, true) != 0)
            return false;
        Field->SetObjectPropertyValue_InContainer(Address, Object.Get());
        return true;
    }

    template <typename T>
    bool Collection(T& Value)
    {
        constexpr bool bMap = std::is_same_v<T, TMap<int32, int32>>;
        constexpr int32 Stride = bMap ? 8 : 4;
        int32 Count = Source ? 0 : Value.Num();
        if (!Bytes(&Count, sizeof(Count)) || Count < 0 || Count > Remaining / Stride)
            return false;
        TArray<int32> Keys;
        if (Source)
            Value.Reserve(Count);
        else
        {
            if constexpr (bMap)
                Value.GenerateKeyArray(Keys);
            else
                Keys = Value.Array();
            Keys.Sort();
        }
        int32 Previous = 0;
        for (int32 Index = 0; Index < Count; ++Index)
        {
            int32 Key = Source ? 0 : Keys[Index];
            if (!Bytes(&Key, sizeof(Key)) || (Index && Key <= Previous))
                return false;
            Previous = Key;
            if constexpr (bMap)
            {
                int32 Item = Source ? 0 : Value.FindChecked(Key);
                if (!Bytes(&Item, sizeof(Item)))
                    return false;
                if (Source)
                    Value.Add(Key, Item);
            }
            else if (Source)
                Value.Add(Key);
        }
        return true;
    }

    bool TransferField(const FProperty* Field, uint8* Address, int32 Depth)
    {
        if (Field->ArrayDim != 1)
            return false;
        if (Field->IsA<FIntProperty>())
            return Tag(6) && Bytes(Field->ContainerPtrToValuePtr<int32>(Address), sizeof(int32));
        if (Field->IsA<FFloatProperty>())
        {
            auto* Value = Field->ContainerPtrToValuePtr<float>(Address);
            return Tag(7) && Bytes(Value, sizeof(float)) && FMath::IsFinite(*Value);
        }
        if (const auto* Bool = CastField<FBoolProperty>(Field))
        {
            uint8 Value = Bool->GetPropertyValue_InContainer(Address) ? 1 : 0;
            if (!Tag(8) || !Bytes(&Value, 1) || Value > 1)
                return false;
            if (Source)
                Bool->SetPropertyValue_InContainer(Address, Value != 0);
            return true;
        }
        if (Field->IsA<FStrProperty>())
            return TransferString(*Field->ContainerPtrToValuePtr<FString>(Address));
        if (const auto* Enum = CastField<FEnumProperty>(Field))
            return TransferEnum(Enum->GetEnum(), Enum->GetUnderlyingProperty(),
                                Field->ContainerPtrToValuePtr<void>(Address));
        if (const auto* Byte = CastField<FByteProperty>(Field))
            return TransferEnum(Byte->Enum, Byte, Field->ContainerPtrToValuePtr<void>(Address));
        if (const auto* Object = CastField<FObjectProperty>(Field))
        {
            if (Object->PropertyClass == AActor::StaticClass())
                return TransferReference<AActor>(Object, Address, 4);
            return Object->PropertyClass == UObject::StaticClass() && TransferReference<UObject>(Object, Address, 9);
        }
        if (const auto* Map = CastField<FMapProperty>(Field))
            return Map->KeyProp->IsA<FIntProperty>() && Map->ValueProp->IsA<FIntProperty>() && Tag(12) &&
                   Collection(*Field->ContainerPtrToValuePtr<TMap<int32, int32>>(Address));
        if (const auto* Set = CastField<FSetProperty>(Field))
            return Set->ElementProp->IsA<FIntProperty>() && Tag(13) &&
                   Collection(*Field->ContainerPtrToValuePtr<TSet<int32>>(Address));
        if (const auto* Array = CastField<FArrayProperty>(Field))
            return Array->Inner->IsA<FIntProperty>() &&
                   TransferArray(*Field->ContainerPtrToValuePtr<TArray<int32>>(Address));
        const auto* Struct = CastField<FStructProperty>(Field);
        if (!Struct || !Struct->Struct)
            return false;
        if (Struct->Struct != TBaseStructure<FVector>::Get())
        {
            if (Depth >= 16 || !Tag(10))
                return false;
            const auto Nested = Describe(Struct->Struct);
            return TransferMembers(Nested, Field->ContainerPtrToValuePtr<uint8>(Address), Depth + 1);
        }
        auto& V = *Field->ContainerPtrToValuePtr<FVector>(Address);
        return Tag(2) && Bytes(&V.X, sizeof(double)) && Bytes(&V.Y, sizeof(double)) && Bytes(&V.Z, sizeof(double)) &&
               !V.ContainsNaN();
    }

    using FMembers = TArray<FOrbitMember, TInlineAllocator<8>>;

    static FMembers Describe(UScriptStruct* Type)
    {
        FMembers Members;
        for (TFieldIterator<FProperty> It(Type); It; ++It)
            Members.Add({Type->GetAuthoredNameForField(*It), *It});
        Members.Sort([](const FOrbitMember& Left, const FOrbitMember& Right)
                     { return Left.Name.Compare(Right.Name, ESearchCase::CaseSensitive) < 0; });
        return Members;
    }

    bool TransferMembers(const FMembers& Members, uint8* Address, int32 Depth = 1)
    {
        for (const auto& Member : Members)
            if (!TransferField(Member.Field, Address, Depth))
                return false;
        return !Members.IsEmpty();
    }

    bool TransferElements(UScriptStruct* Type, FScriptArray* Array, const FMembers& Members)
    {
        const int32 Stride = Type->GetStructureSize();
        const uint32 Alignment = Type->GetMinAlignment();
        int32 Count = Source ? 0 : Array->Num();
        // Each member consumes at least a tag and a byte. Bound allocation before constructing any elements.
        if (!Bytes(&Count, sizeof(Count)) || Count < 0 ||
            int64(Count) * (int32(sizeof(int32)) + 2LL * Members.Num()) > Remaining ||
            int64(Count) * Stride > MaxStructBytes * 8)
            return false;
        FScriptArray Pending;
        FScriptArray* Values = Source ? &Pending : Array;
        if (Source && Count)
        {
            Pending.Add(Count, Stride, Alignment);
            Type->InitializeStruct(Pending.GetData(), Count);
        }
        bool bValid = true;
        auto* Data = static_cast<uint8*>(Values->GetData());
        for (int32 Index = 0; Index < Count; ++Index)
        {
            int32 Length = 0;
            const int32 Header = Encoded.Num();
            if (!Bytes(&Length, sizeof(Length)) || Length < 0 || Length > Remaining)
            {
                bValid = false;
                break;
            }
            const int32 Before = Remaining;
            if (!TransferMembers(Members, Data + Index * Stride) || (Source && Length != Before - Remaining))
            {
                bValid = false;
                break;
            }
            if (!Source)
            {
                Length = Before - Remaining;
                FMemory::Memcpy(Encoded.GetData() + Header, &Length, sizeof(Length));
            }
        }
        if (!Source)
            return bValid;
        bValid &= Remaining == 0;
        // Move only complete arrays. Destroy the old non-trivial elements before transferring ownership.
        if (bValid && Array)
        {
            if (Array->Num())
                Type->DestroyStruct(Array->GetData(), Array->Num());
            Array->MoveAssign(Pending, Stride, Alignment);
        }
        if (Pending.Num())
            Type->DestroyStruct(Pending.GetData(), Pending.Num());
        return bValid;
    }

  public:
    FOrbitStructTransfer(const void* Input, int32 Size) : Source(static_cast<const uint8*>(Input)), Remaining(Size) {}

    bool Run(UScriptStruct* Type, bool bArray, void* Address)
    {
        const auto Members = Describe(Type);
        if (Members.IsEmpty())
            return false;
        if (bArray)
            return TransferElements(Type, static_cast<FScriptArray*>(Address), Members);
        if (!Source)
            return TransferMembers(Members, static_cast<uint8*>(Address));
        FStructOnScope Pending(Type);
        if (!TransferMembers(Members, Pending.GetStructMemory()) || Remaining)
            return false;
        if (Address)
            Type->CopyScriptStruct(Address, Pending.GetStructMemory());
        return true;
    }

    template <typename T>
    int32 RunCollection(T& Value, void* Data, int32 Capacity)
    {
        if (Source)
        {
            T Pending;
            if (!Collection(Pending) || Remaining)
                return -4;
            Value = MoveTemp(Pending);
            return 0;
        }
        if (!Collection(Value))
            return -4;
        if (Encoded.Num() <= Capacity)
            FMemory::Memcpy(Data, Encoded.GetData(), Encoded.Num());
        return Encoded.Num();
    }

    TArray<uint8> TakeBytes()
    {
        return MoveTemp(Encoded);
    }
};

template <typename T>
int32 TransferCollection(T& Value, void* Data, int32 Count, bool bWrite)
{
    if (Count < 0 || Count > MaxStructBytes || (Count && !Data) || (bWrite && !Count))
        return -2;
    FOrbitStructTransfer Transfer(bWrite ? Data : nullptr, bWrite ? Count : MaxStructBytes);
    return Transfer.RunCollection(Value, Data, Count);
}

int32 TransferValue(UScriptStruct* Type, void* Address, bool bArray, void* Data, int32 Count, bool bWrite)
{
    if (!Type || !Address || Count < 0 || Count > MaxStructBytes || (Count && !Data) || (bWrite && !Count))
        return -2;
    if (bWrite)
        return FOrbitScriptBuffer::DecodeStruct(Type, bArray, {static_cast<const uint8*>(Data), Count}, Address) ? 0
                                                                                                                 : -4;
    TArray<uint8> Encoded;
    if (!FOrbitScriptBuffer::EncodeStruct(Type, bArray, Address, Encoded))
        return -4;
    if (Encoded.Num() <= Count)
        FMemory::Memcpy(Data, Encoded.GetData(), Encoded.Num());
    return Encoded.Num();
}
}

int32 FOrbitScriptBuffer::Transfer(TMap<int32, int32>& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    return Kind == 12 ? TransferCollection(Value, Data, Count, bWrite) : -2;
}

int32 FOrbitScriptBuffer::Transfer(TSet<int32>& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    return Kind == 13 ? TransferCollection(Value, Data, Count, bWrite) : -2;
}

bool FOrbitScriptBuffer::EncodeStruct(UScriptStruct* Type, bool bArray, const void* Value, TArray<uint8>& Bytes)
{
    FOrbitStructTransfer Transfer(nullptr, MaxStructBytes);
    if (!Type || !Value || !Transfer.Run(Type, bArray, const_cast<void*>(Value)))
        return false;
    Bytes = Transfer.TakeBytes();
    return true;
}

bool FOrbitScriptBuffer::DecodeStruct(UScriptStruct* Type, bool bArray, TConstArrayView<uint8> Bytes, void* Value)
{
    if (!Type || Bytes.IsEmpty() || Bytes.Num() > MaxStructBytes)
        return false;
    FOrbitStructTransfer Transfer(Bytes.GetData(), Bytes.Num());
    return Transfer.Run(Type, bArray, Value);
}

int32 FOrbitScriptBuffer::TransferStruct(UScriptStruct* Type, void* Address, int32 Kind, void* Data, int32 Count,
                                         bool bWrite)
{
    return Kind == 10 ? TransferValue(Type, Address, false, Data, Count, bWrite) : -2;
}

int32 FOrbitScriptBuffer::TransferStructArray(UScriptStruct* Type, void* Address, int32 Kind, void* Data, int32 Count,
                                              bool bWrite)
{
    return Kind == 11 ? TransferValue(Type, Address, true, Data, Count, bWrite) : -2;
}
