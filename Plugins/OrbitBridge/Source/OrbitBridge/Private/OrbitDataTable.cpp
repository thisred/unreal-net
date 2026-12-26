#include "OrbitActors.h"

#include "Engine/DataTable.h"
#include "OrbitBlueprintInspection.h"
#include "OrbitScriptBuffer.h"
#include "StructUtils/UserDefinedStruct.h"

namespace OrbitNative
{
int32 CDECL ReadDataTable(uint64 Key, const TCHAR* Type, int32 TypeLength, const TCHAR* Name, int32 NameLength,
                          uint8* Data, int32 Capacity)
{
    static_assert(PLATFORM_LITTLE_ENDIAN && sizeof(TCHAR) == 2);
    constexpr int32 MaxBytes = 1024 * 1024;
    if (!IsInGameThread() || Capacity < 0 || Capacity > MaxBytes || (Capacity && !Data))
        return -2;
    UObject* Object = ResolveTrackedObject(Key);
    if (!Object)
        return -1;
    const UDataTable* Table = Cast<UDataTable>(Object);
    if (!Table)
        return -4;

    TArray<uint8> Bytes;
    if (!TypeLength && !NameLength)
    {
        // Preserve UE's iteration order. Never copy a partial name list to the caller.
        const auto& Rows = Table->GetRowMap();
        const int32 Count = Rows.Num();
        Bytes.Append(reinterpret_cast<const uint8*>(&Count), sizeof(Count));
        for (const auto& Row : Rows)
        {
            const FString Label = Row.Key.ToString();
            const int32 Length = Label.Len();
            const int32 Size = Length * int32(sizeof(TCHAR));
            if (Length <= 0 || Length >= NAME_SIZE || Bytes.Num() > MaxBytes - int32(sizeof(Length)) - Size)
                return -3;
            Bytes.Append(reinterpret_cast<const uint8*>(&Length), sizeof(Length));
            Bytes.Append(reinterpret_cast<const uint8*>(*Label), Size);
        }
    }
    else
    {
        int32 NullIndex;
        if (!Type || TypeLength <= 0 || TypeLength >= 2 * NAME_SIZE + 40 || !Name || NameLength <= 0 ||
            NameLength >= NAME_SIZE || FStringView(Type, TypeLength).FindChar(0, NullIndex) ||
            FStringView(Name, NameLength).FindChar(0, NullIndex))
            return -2;
        const FString Expected(TypeLength, Type);
        const UScriptStruct* RowType = Table->GetRowStruct();
        if (!IsValid(RowType))
            return -4;
        FString Actual = RowType->GetPathName();
        if (Expected.Contains(TEXT(":layout=")) && RowType->IsA<UUserDefinedStruct>())
            Actual += TEXT(":layout=") + BlueprintProxy::ValueLayout(RowType);
        if (!Actual.Equals(Expected, OrbitNative::ReflectedNameCase))
            return -4;
        // UE accepts Blueprint user-defined rows without a native FTableRowBase superclass.
        const bool bBlueprintRow = Expected.StartsWith(TEXT("/Game/")) && RowType->IsA<UUserDefinedStruct>();
        if (!bBlueprintRow && (!Expected.StartsWith(TEXT("/Script/OrbitBridge."), ESearchCase::CaseSensitive) ||
                               !RowType->IsChildOf(FTableRowBase::StaticStruct())))
            return -4;
        // Find misses without interning arbitrary strings in the global name table.
        const FName Id(NameLength, Name, FNAME_Find);
        const uint8* Row = Id.IsNone() ? nullptr : Table->FindRowUnchecked(Id);
        if (!Row)
            return 0;
        if (!FOrbitScriptBuffer::EncodeStruct(const_cast<UScriptStruct*>(RowType), false, Row, Bytes, bBlueprintRow))
            return -3;
    }
    if (Bytes.Num() <= Capacity)
        FMemory::Memcpy(Data, Bytes.GetData(), Bytes.Num());
    return Bytes.Num();
}
} // namespace OrbitNative
