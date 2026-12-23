#include "OrbitScriptBuffer.h"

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

    bool TransferField(const FProperty* Field, uint8* Address)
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
        if (const auto* Array = CastField<FArrayProperty>(Field))
            return Array->Inner->IsA<FIntProperty>() &&
                   TransferArray(*Field->ContainerPtrToValuePtr<TArray<int32>>(Address));
        const auto* Struct = CastField<FStructProperty>(Field);
        if (!Struct || Struct->Struct != TBaseStructure<FVector>::Get())
            return false;
        auto& V = *Field->ContainerPtrToValuePtr<FVector>(Address);
        return Tag(2) && Bytes(&V.X, sizeof(double)) && Bytes(&V.Y, sizeof(double)) && Bytes(&V.Z, sizeof(double)) &&
               !V.ContainsNaN();
    }

    TArray<FOrbitMember, TInlineAllocator<8>> Members;

    bool TransferMembers(uint8* Address)
    {
        for (const auto& Member : Members)
            if (!TransferField(Member.Field, Address))
                return false;
        return true;
    }

    bool TransferElements(UScriptStruct* Type, FScriptArray* Array)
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
            if (!TransferMembers(Data + Index * Stride) || (Source && Length != Before - Remaining))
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
        for (TFieldIterator<FProperty> It(Type); It; ++It)
            Members.Add({Type->GetAuthoredNameForField(*It), *It});
        if (Members.IsEmpty())
            return false;
        Members.Sort([](const FOrbitMember& Left, const FOrbitMember& Right)
                     { return Left.Name.Compare(Right.Name, ESearchCase::CaseSensitive) < 0; });
        if (bArray)
            return TransferElements(Type, static_cast<FScriptArray*>(Address));
        if (!Source)
            return TransferMembers(static_cast<uint8*>(Address));
        FStructOnScope Pending(Type);
        if (!TransferMembers(Pending.GetStructMemory()) || Remaining)
            return false;
        if (Address)
            Type->CopyScriptStruct(Address, Pending.GetStructMemory());
        return true;
    }

    TArray<uint8> TakeBytes()
    {
        return MoveTemp(Encoded);
    }
};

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
