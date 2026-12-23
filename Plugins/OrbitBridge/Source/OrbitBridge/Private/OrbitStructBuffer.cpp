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

  public:
    FOrbitStructTransfer(const void* Input, int32 Size) : Source(static_cast<const uint8*>(Input)), Remaining(Size) {}

    int32 Run(UScriptStruct* Type, void* Address, void* Data, int32 Capacity)
    {
        TArray<FOrbitMember, TInlineAllocator<8>> Members;
        for (TFieldIterator<FProperty> It(Type); It; ++It)
            Members.Add({Type->GetAuthoredNameForField(*It), *It});
        if (Members.IsEmpty())
            return -2;
        Members.Sort([](const FOrbitMember& Left, const FOrbitMember& Right)
                     { return Left.Name.Compare(Right.Name, ESearchCase::CaseSensitive) < 0; });

        // Never mutate a live struct until every field and the exact packet length have been checked.
        FStructOnScope Pending(Source ? Type : nullptr);
        uint8* Target = Source ? Pending.GetStructMemory() : static_cast<uint8*>(Address);
        for (const auto& Member : Members)
            if (!TransferField(Member.Field, Target))
                return -4;
        if (Source)
        {
            if (Remaining)
                return -4;
            Type->CopyScriptStruct(Address, Target);
            return 0;
        }
        if (Encoded.Num() <= Capacity)
            FMemory::Memcpy(Data, Encoded.GetData(), Encoded.Num());
        return Encoded.Num();
    }
};
}

int32 FOrbitScriptBuffer::TransferStruct(UScriptStruct* Type, void* Address, int32 Kind, void* Data, int32 Count,
                                         bool bWrite)
{
    if (Kind != 10 || !Type || !Address || Count < 0 || Count > MaxStructBytes || (Count && !Data) ||
        (bWrite && !Count))
        return -2;
    FOrbitStructTransfer Transfer(bWrite ? Data : nullptr, bWrite ? Count : MaxStructBytes);
    return Transfer.Run(Type, Address, Data, Count);
}
