#pragma once

#include "Components/ActorComponent.h"
#include "Components/PrimitiveComponent.h"
#include "OrbitActors.h"
#include "SceneTypes.h"

namespace OrbitNative
{
// WorldArrays.cs uses object keys or UTF-16 code units. Status 1 requests a larger caller-owned buffer.
inline constexpr int32 MaxWorldArrayUnits = 65536;

inline int32 GetWorldArrayKey(AActor* Actor, uint64* Out)
{
    if (!Actor)
        return -1;
    *Out = FindActorKey(Actor);
    return *Out ? 0 : -3;
}

inline int32 GetWorldArrayKey(UActorComponent* Component, uint64* Out)
{
    return Component ? TrackActorComponent(Component, Out) : -1;
}

template <typename T> int32 CopyWorldArray(const TArray<T*>& Values, void* Buffer, int32 Capacity, int32* Count)
{
    if (!Buffer || !Count || Capacity < 0 || Capacity > MaxWorldArrayUnits || Values.Num() > MaxWorldArrayUnits)
        return -2;
    *Count = Values.Num();
    if (*Count > Capacity)
        return 1;
    uint64* Keys = static_cast<uint64*>(Buffer);
    for (int32 Index = 0; Index < Values.Num(); ++Index)
    {
        const int32 Status = GetWorldArrayKey(Values[Index], Keys + Index);
        if (Status != 0)
            return Status;
    }
    return 0;
}

inline int32 CopyWorldArray(const TArray<FName>& Values, void* Buffer, int32 Capacity, int32* Count)
{
    if (!Buffer || !Count || Capacity < 0 || Capacity > MaxWorldArrayUnits || Values.Num() > MaxWorldArrayUnits)
        return -2;
    TCHAR* Text = static_cast<TCHAR*>(Buffer);
    int32 Used = 0;
    for (const FName& Value : Values)
    {
        const FString Name = Value.ToString();
        if (Name.Len() >= MaxWorldArrayUnits - Used)
            return -2;
        if (Name.Len() < Capacity - Used)
        {
            Text[Used] = static_cast<TCHAR>(Name.Len());
            FMemory::Memcpy(Text + Used + 1, *Name, Name.Len() * sizeof(TCHAR));
        }
        Used += Name.Len() + 1;
    }
    *Count = Used;
    return Used > Capacity ? 1 : 0;
}

inline bool ReadPrimitiveFloats(int32 Index, const float* Data, int32 Count, TArray<float>& Values)
{
    // UE silently clamps writes. Reject the entire range before changing the component.
    constexpr int32 Limit = FCustomPrimitiveData::NumCustomPrimitiveDataFloats;
    if (Index < 0 || Index >= Limit || Count < 0 || Count > Limit - Index || (Count && !Data))
        return false;
    if (Count > 0)
        Values.Append(Data, Count);
    for (float Value : Values)
    {
        if (!FMath::IsFinite(Value))
            return false;
    }
    return true;
}
} // namespace OrbitNative
