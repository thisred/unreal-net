#pragma once

#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"
#include "UObject/Class.h"
#include "UObject/ObjectPtr.h"
#include "UObject/ReflectedTypeAccessors.h"
#include "UObject/SoftObjectPtr.h"
#include <type_traits>

class AActor;
class UActorComponent;
class FSoftObjectProperty;
class FScriptInterface;
struct FGameplayTag;
struct FGameplayTagContainer;
struct FPrimaryAssetType;
struct FPrimaryAssetId;

template <typename P>
concept COrbitSoftPointer = std::is_same_v<P, TSoftObjectPtr<typename P::ElementType>> ||
                            std::is_same_v<P, TSoftClassPtr<typename P::ElementType>>;

// A soft class is constrained by MetaClass, a soft object by PropertyClass.
struct ORBITBRIDGE_API FOrbitSoftType
{
    static constexpr uint8 ObjectKind = 25;
    static constexpr uint8 ClassKind = 26;
    UClass* Base;
    uint8 Kind;

    static FOrbitSoftType FromProperty(const FSoftObjectProperty& Field);
    template <COrbitSoftPointer P> static FOrbitSoftType Of()
    {
        using T = typename P::ElementType;
        return {T::StaticClass(), std::is_same_v<P, TSoftClassPtr<T>> ? ClassKind : ObjectKind};
    }
    bool Accepts(const FString& Path) const;
    int32 Transfer(FString& Path, int32 RequestKind, void* Data, int32 Count, bool bWrite) const;
};

/** Counts are elements. A short read returns the required count without copying. Writes return zero on success. */
struct ORBITBRIDGE_API FOrbitScriptBuffer
{
    static const FProperty* FindDeclaredProperty(UClass* Owner, FName Name);
    static bool IsManagedActorClass(const UClass* Type);
    static bool IsManagedComponentClass(const UClass* Type);
    static bool IsLiveComponent(UActorComponent* Component);
    static constexpr uint8 ComponentKind = 17; // ScriptValueKind.Component
    static constexpr uint8 NameKind = 21;
    static constexpr uint8 TextKind = 22;
    static constexpr uint8 ClassKind = 24;
    static constexpr uint8 InterfaceKind = 28;
    static constexpr uint8 DoubleKind = 33;
    template <COrbitSoftPointer P>
    static int32 Transfer(P& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
    {
        FString Path = bWrite ? FString() : Value.ToSoftObjectPath().ToString();
        const int32 Result = FOrbitSoftType::Of<P>().Transfer(Path, Kind, Data, Count, bWrite);
        if (bWrite && Result == 0)
            Value = P(FSoftObjectPath(Path));
        return Result;
    }
    static int32 TransferClass(UClass* Base, UClass*& Value, int32 Kind, void* Data, int32 Count, bool bWrite);
    template <typename T>
    static int32 Transfer(TSubclassOf<T>& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
    {
        UClass* Class = Value.GetGCPtr().Get();
        const int32 Result = TransferClass(T::StaticClass(), Class, Kind, Data, Count, bWrite);
        if (bWrite && Result == 0)
            Value = Class;
        return Result;
    }
    static int32 Transfer(FName& Value, int32 Kind, void* Data, int32 Count, bool bWrite);
    static int32 Transfer(FText& Value, int32 Kind, void* Data, int32 Count, bool bWrite);
    static int32 Transfer(FString& Value, int32 Kind, void* Data, int32 Count, bool bWrite);
    static int32 Transfer(FVector& Value, int32 Kind, void* Data, int32 Count, bool bWrite);
    static int32 Transfer(double& Value, int32 Kind, void* Data, int32 Count, bool bWrite);
    static int32 Transfer(TArray<int32>& Value, int32 Kind, void* Data, int32 Count, bool bWrite);
    static int32 Transfer(TMap<int32, int32>& Value, int32 Kind, void* Data, int32 Count, bool bWrite);
    static int32 Transfer(TSet<int32>& Value, int32 Kind, void* Data, int32 Count, bool bWrite);
    static int32 Transfer(TObjectPtr<AActor>& Value, int32 Kind, void* Data, int32 Count, bool bWrite);
    static int32 Transfer(TObjectPtr<UActorComponent>& Value, int32 Kind, void* Data, int32 Count, bool bWrite);
    static int32 Transfer(TObjectPtr<UObject>& Value, int32 Kind, void* Data, int32 Count, bool bWrite);
    static int32 TransferTypedObject(const FProperty* Property, void* Address, int32 Kind, void* Data, int32 Count,
                                     bool bWrite);
    static constexpr uint8 WeakKind = 27; // ScriptValueKind.Weak
    static int32 TransferWeak(const FProperty* Property, void* Address, int32 Kind, void* Data, int32 Count,
                              bool bWrite);
    static int32 TransferInterfaceValue(UClass* Interface, FScriptInterface& Value, void* Data, int32 Count, bool bWrite);
    static int32 TransferInterface(const FProperty* Property, void* Address, int32 Kind, void* Data, int32 Count,
                                   bool bWrite);
    static int32 TransferStruct(UScriptStruct* Type, void* Address, int32 Kind, void* Data, int32 Count, bool bWrite);
    static int32 TransferStructArray(UScriptStruct* Type, void* Address, int32 Kind, void* Data, int32 Count,
                                     bool bWrite);
    // C# sees snapshots keyed by a stable game ID. Replication IDs stay private to UE.
    template <typename T, typename Serializer>
    static int32 TransferFastArray(Serializer& State, int32 T::*Key, int32 Kind, void* Data, int32 Count, bool bWrite)
    {
        TArray<T> Values;
        if (!bWrite)
        {
            Values.Reserve(State.Items.Num());
            for (const auto& Item : State.Items) Values.Add(Item.Value);
            return TransferStructArray(T::StaticStruct(), &Values, Kind, Data, Count, false);
        }
        const int32 Result = TransferStructArray(T::StaticStruct(), &Values, Kind, Data, Count, true);
        if (Result != 0) return Result;
        TMap<int32, int32> Incoming;
        for (int32 I = 0; I < Values.Num(); ++I)
        {
            const int32 Id = Values[I].*Key;
            if (Incoming.Contains(Id)) return -4;
            Incoming.Add(Id, I);
        }
        bool bRemoved = false;
        for (int32 I = State.Items.Num() - 1; I >= 0; --I)
        {
            auto& Item = State.Items[I];
            int32 Source;
            if (!Incoming.RemoveAndCopyValue(Item.Value.*Key, Source))
            {
                State.Items.RemoveAtSwap(I, 1, EAllowShrinking::No);
                bRemoved = true;
            }
            else if (!T::StaticStruct()->CompareScriptStruct(&Item.Value, &Values[Source], 0))
            {
                Item.Value = MoveTemp(Values[Source]);
                State.MarkItemDirty(Item);
            }
        }
        if (bRemoved) State.MarkArrayDirty();
        for (const auto& Pair : Incoming)
        {
            auto& Item = State.Items.AddDefaulted_GetRef();
            Item.Value = MoveTemp(Values[Pair.Value]);
            State.MarkItemDirty(Item);
        }
        return 0;
    }

    // bNative encodes a single reflected record with the same header and field order as a Blueprint proxy.
    static bool EncodeStruct(UScriptStruct* Type, bool bArray, const void* Value, TArray<uint8>& Bytes, bool bNative = false);
    static bool DecodeStruct(UScriptStruct* Type, bool bArray, TConstArrayView<uint8> Bytes, void* Value);
    static int32 TransferElement(const FProperty* Property, void* Value, void* Data, int32 Count, bool bWrite);
    static int32 TransferNestedElement(const FProperty* Property, void* Value, void* Data, int32 Count, bool bWrite);
    static int32 TransferInstanceElement(const FProperty* Property, void* Value, int32 Kind, void* Data, int32 Count,
                                        bool bWrite);
    static FName ContainerType(const FProperty* Property);
    static bool EncodeContainer(const FProperty* Property, const void* Value, TArray<uint8>& Bytes);
    static bool DecodeContainer(const FProperty* Property, TConstArrayView<uint8> Bytes, void* Value);
    static int32 TransferContainer(const FProperty* Property, void* Value, int32 Kind, void* Data, int32 Count,
                                   bool bWrite);

    // Core math types have TBaseStructure registrations, not generated StaticStruct methods.
    template <typename T>
    static constexpr bool IsMathStruct = std::is_same_v<T, FRotator> || std::is_same_v<T, FTransform> ||
                                         std::is_same_v<T, FLinearColor>;

    template <typename T> static UScriptStruct* StructType()
    {
        if constexpr (IsMathStruct<T>)
            return TBaseStructure<T>::Get();
        else
            return T::StaticStruct();
    }

    template <typename T>
        requires (IsMathStruct<T> || std::is_same_v<T, FGameplayTag> || std::is_same_v<T, FGameplayTagContainer> ||
                  std::is_same_v<T, FPrimaryAssetId> || std::is_same_v<T, FPrimaryAssetType>)
    static int32 Transfer(T& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
    {
        return TransferStruct(StructType<T>(), &Value, Kind, Data, Count, bWrite);
    }

    template <typename T>
        requires (IsMathStruct<T> || std::is_same_v<T, FGameplayTag> || std::is_same_v<T, FGameplayTagContainer> ||
                  std::is_same_v<T, FPrimaryAssetId> || std::is_same_v<T, FPrimaryAssetType>)
    static int32 Transfer(TArray<T>& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
    {
        return TransferStructArray(StructType<T>(), &Value, Kind, Data, Count, bWrite);
    }

    template <typename T>
        requires std::is_enum_v<T>
    static int32 Transfer(T& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
    {
        static_assert(std::is_same_v<std::underlying_type_t<T>, uint8>);
        uint8 Byte = static_cast<uint8>(Value);
        const int32 Result = TransferEnum(StaticEnum<T>(), Byte, Kind, Data, Count, bWrite);
        if (bWrite && Result == 0)
            Value = static_cast<T>(Byte);
        return Result;
    }

  private:
    static int32 TransferEnum(const UEnum* Type, uint8& Byte, int32 Kind, void* Data, int32 Count, bool bWrite);
};
