#pragma once

#include "CoreMinimal.h"
#include "Misc/TVariant.h"
#include "OrbitScriptBuffer.h"
#include "UObject/Object.h"
#include "UObject/ReflectedTypeAccessors.h"
#include "UObject/ScriptInterface.h"
#include <type_traits>

class AActor;
class UActorComponent;
class FOrbitComponentBinding;
class IOrbitManagedOwner;
class IOrbitObjectBinding;

/** One synchronous call. Slots 0..15 are arguments and slot 16 is the return value. */
struct ORBITBRIDGE_API FOrbitCallFrame
{
    /** Report conversion failures before any ref/out values are published. */
    static void Reject(const UObject* Receiver, const TCHAR* Method, const TCHAR* Stage);
    /** Consume this call's transport/conversion status independently of the gameplay result. */
    static bool TryInvoke(TFunctionRef<void()> Invoke);
    bool Put(int32 Index, const FString& Value);
    bool Put(int32 Index, const FScriptDelegate& Value) { return Store(Index, Value); }
    bool Put(int32 Index, const FName& Value) { return Store(Index, Value); }
    bool Put(int32 Index, const FText& Value) { return Store(Index, Value); }
    bool Put(int32 Index, const FVector& Value);
    bool Put(int32 Index, const TArray<int32>& Value);
    bool Put(int32 Index, const TMap<int32, int32>& Value);
    bool Put(int32 Index, const TSet<int32>& Value);
    bool Put(int32 Index, AActor* Value);
    bool Put(int32 Index, UActorComponent* Value);
    bool PutNativeComponent(int32 Index, UActorComponent* Value);
    bool GetNativeComponent(int32 Index, UActorComponent*& Value) const;
    bool Put(int32 Index, UObject* Value);
    bool PutMappedEnum(int32 Index, uint8 Byte);
    bool GetMappedEnum(int32 Index, uint8& Byte) const;
    bool Put(int32 Index, int32 Value);
    bool Put(int32 Index, float Value);
    bool Put(int32 Index, double Value);
    bool Put(int32 Index, bool Value);

    bool PutSoftValue(int32 Index, FOrbitSoftType Type, const FString& Path);
    bool GetSoftValue(int32 Index, FOrbitSoftType Type, FString& Path) const;
    template <COrbitSoftPointer P> bool Put(int32 Index, const P& Value)
    {
        return PutSoftValue(Index, FOrbitSoftType::Of<P>(), Value.ToSoftObjectPath().ToString());
    }
    template <COrbitSoftPointer P> bool Get(int32 Index, P& Value) const
    {
        FString Path;
        if (!GetSoftValue(Index, FOrbitSoftType::Of<P>(), Path))
            return false;
        Value = P(FSoftObjectPath(Path));
        return true;
    }

    bool PutClassValue(int32 Index, UClass* Base, UClass* Value);
    bool GetClassValue(int32 Index, UClass* Base, UClass*& Value) const;
    template <typename T> bool Put(int32 Index, TSubclassOf<T> Value)
    {
        return PutClassValue(Index, T::StaticClass(), Value.GetGCPtr().Get());
    }
    template <typename T> bool Get(int32 Index, TSubclassOf<T>& Value) const
    {
        UClass* Class;
        if (!GetClassValue(Index, T::StaticClass(), Class))
            return false;
        Value = Class;
        return true;
    }

    bool PutStruct(int32 Index, UScriptStruct* Type, bool bArray, const void* Source);
    bool GetStruct(int32 Index, UScriptStruct* Type, bool bArray, void* Target) const;
    bool PutPayload(int32 Index, UScriptStruct* Type, bool bArray, const TArray<uint8>& Bytes);
    bool GetPayload(int32 Index, UScriptStruct* Type, bool bArray, TArray<uint8>& Bytes) const;
    bool PutContainer(int32 Index, const FProperty* Property, const void* Source);
    bool GetContainer(int32 Index, const FProperty* Property, void* Target) const;
    bool PutContainerPayload(int32 Index, FName Type, const TArray<uint8>& Bytes);
    bool GetContainerPayload(int32 Index, const FProperty* Property, TArray<uint8>& Bytes) const;

    template <typename T>
        requires (FOrbitScriptBuffer::IsMathStruct<T> || requires { T::StaticStruct(); })
    bool Put(int32 Index, const T& Value)
    {
        return PutStruct(Index, FOrbitScriptBuffer::StructType<T>(), false, &Value);
    }

    template <typename T>
        requires (FOrbitScriptBuffer::IsMathStruct<T> || requires { T::StaticStruct(); })
    bool Put(int32 Index, const TArray<T>& Value)
    {
        return PutStruct(Index, FOrbitScriptBuffer::StructType<T>(), true, &Value);
    }

    template <typename T>
        requires (FOrbitScriptBuffer::IsMathStruct<T> || requires { T::StaticStruct(); })
    bool Get(int32 Index, TArray<T>& Value) const
    {
        return GetStruct(Index, FOrbitScriptBuffer::StructType<T>(), true, &Value);
    }

    template <typename T>
        requires std::is_enum_v<T>
    bool Put(int32 Index, T Value)
    {
        static_assert(std::is_same_v<std::underlying_type_t<T>, uint8>);
        return PutEnum(Index, StaticEnum<T>(), static_cast<uint8>(Value));
    }

    bool Get(int32 Index, AActor*& Out) const;
    bool Get(int32 Index, UActorComponent*& Out) const;
    bool Get(int32 Index, UObject*& Out) const;

    // Generated classes can reference each other. Defer the upcast and class check until
    // template instantiation, when both declarations are complete. Keep component,
    // actor and tracked UObject handles in separate variants.
    template <typename T>
    using TReferenceBase = std::conditional_t<std::is_base_of_v<FOrbitComponentBinding, T>, UActorComponent,
                           std::conditional_t<std::is_base_of_v<IOrbitManagedOwner, T>, AActor, UObject>>;

    template <typename T> bool Put(int32 Index, T* Value)
    {
        static_assert(!std::is_same_v<TReferenceBase<T>, UObject> || std::is_base_of_v<IOrbitObjectBinding, T>);
        TReferenceBase<T>* Object = Value;
        return (!Object || Object->IsA(T::StaticClass())) && Put(Index, Object);
    }

    template <typename T> bool Get(int32 Index, T*& Out) const
    {
        static_assert(!std::is_same_v<TReferenceBase<T>, UObject> || std::is_base_of_v<IOrbitObjectBinding, T>);
        TReferenceBase<T>* Object;
        if (!Get(Index, Object) || (Object && !Object->IsA(T::StaticClass())))
            return false;
        Out = static_cast<T*>(Object);
        return true;
    }

    template <typename T> bool Get(int32 Index, T& Out) const
    {
        if constexpr (FOrbitScriptBuffer::IsMathStruct<T> || requires { T::StaticStruct(); })
        {
            return GetStruct(Index, FOrbitScriptBuffer::StructType<T>(), false, &Out);
        }
        else if constexpr (std::is_enum_v<T>)
        {
            static_assert(std::is_same_v<std::underlying_type_t<T>, uint8>);
            uint8 Byte;
            if (!GetEnum(Index, StaticEnum<T>(), Byte))
                return false;
            Out = static_cast<T>(Byte);
            return true;
        }
        else
        {
            const T* Value = Find<T>(Index);
            if (!Value)
                return false;
            Out = *Value;
            return true;
        }
    }

    template <typename T> bool Put(int32 Index, const TScriptInterface<T>& Value)
    {
        return PutInterface(Index, T::UClassType::StaticClass(), Value);
    }
    template <typename T> bool Get(int32 Index, TScriptInterface<T>& Value) const
    {
        return GetInterface(Index, T::UClassType::StaticClass(), Value);
    }
    bool PutInterface(int32 Index, UClass* Contract, const FScriptInterface& Value);
    bool GetInterface(int32 Index, UClass* Contract, FScriptInterface& Value) const;

    // Shared notify states have no world outside the duration of a mesh callback.
    UWorld* NotifyWorld = nullptr;
    static bool DispatchAnimNotify(UFunction* Function, void* Params, TFunctionRef<int32(FOrbitCallFrame&)> Invoke);
    static bool DispatchNativeEvent(UFunction* Function, void* Params, TConstArrayView<uint8> Signature,
                                    TFunctionRef<int32(FOrbitCallFrame&)> Invoke);
    bool TransferNativeValue(int32 Index, const FProperty& Field, void* Container, bool bWrite);
    int32 Transfer(int32 Index, int32 Kind, void* Data, int32 Count, bool bWrite);

    /** A Blueprint thunk can report a default return even though its managed parent failed. */
    int32 PreserveFailure(int32 Result)
    {
        if (!Error)
            Error = Result;
        return Error;
    }

  private:
    struct FEnumValue
    {
        const UEnum* Type;
        uint8 Byte;
    };
    bool PutEnum(int32 Index, const UEnum* Type, uint8 Byte);
    bool GetEnum(int32 Index, const UEnum* Type, uint8& Out) const;

    struct FObjectValue
    {
        uint64 Key;
    };

    struct FComponentValue
    {
        uint64 Key;
    };

    struct FStructValue
    {
        UScriptStruct* Type;
        bool bArray;
        TArray<uint8> Bytes;
    };

    const FStructValue* FindStruct(int32 Index, UScriptStruct* Type, bool bArray) const;

    struct FContainerValue
    {
        FName Type;
        TArray<uint8> Bytes;
    };
    const FContainerValue* FindContainer(int32 Index, FName Type) const;

    struct FClassValue
    {
        TWeakObjectPtr<UClass> Base;
        TWeakObjectPtr<UClass> Value;
    };

    struct FSoftValue
    {
        TWeakObjectPtr<UClass> Base;
        uint8 Kind;
        FString Path;

        bool Matches(FOrbitSoftType Type) const
        {
            return Kind == Type.Kind && !Base.IsStale() && (!Base.IsValid() || Base.Get() == Type.Base);
        }
    };

    struct FInterfaceValue
    {
        uint8 Bytes[1 + sizeof(uint64)] = {};
    };

    // Kinds 10 and 11 share the struct variant. 15 and 16 are property-only operations.
    using FValue = TVariant<FEmptyVariantState, FString, FVector, TArray<int32>, uint64, FEnumValue, int32, float, bool,
                            FObjectValue, FStructValue, TMap<int32, int32>, TSet<int32>, FContainerValue,
                            FComponentValue, FName, FText, FClassValue, FSoftValue, FInterfaceValue, FScriptDelegate, double>;
    FValue Slots[17];
    int32 Error = 0;

    template <typename T> const T* Find(int32 Index) const
    {
        return !Error && static_cast<uint32>(Index) < UE_ARRAY_COUNT(Slots) ? Slots[Index].TryGet<T>() : nullptr;
    }

    template <typename T> bool Store(int32 Index, const T& Value)
    {
        if (Error || static_cast<uint32>(Index) >= UE_ARRAY_COUNT(Slots))
            return false;
        FValue& Slot = Slots[Index];
        if (!Slot.IsType<FEmptyVariantState>() && !Slot.IsType<T>())
            return false;
        Slot.Set<T>(Value);
        return true;
    }

};

/** A managed base call may enter only the qualified native parent of the active override. */
class ORBITBRIDGE_API FOrbitNativeParent final
{
  public:
    FOrbitNativeParent(const UObject* Target, FStringView Method, TConstArrayView<uint8> Pins,
                       TFunctionRef<bool(FOrbitCallFrame&)> Callback);
    ~FOrbitNativeParent();
    FOrbitNativeParent(const FOrbitNativeParent&) = delete;
    FOrbitNativeParent& operator=(const FOrbitNativeParent&) = delete;

    static bool Call(const UObject* Target, FStringView Method, TConstArrayView<uint8> Pins, FOrbitCallFrame& Frame);

  private:
    const UObject* Owner;
    FStringView Name;
    TConstArrayView<uint8> Signature;
    TFunctionRef<bool(FOrbitCallFrame&)> Invoke;
    FOrbitNativeParent* Previous;
    bool bConsumed = false;
};

/** Per-instance state shared by script components and generated UObjects during synchronous calls. */
struct FOrbitScriptDispatch
{
    int32 CallManaged(const UObject* Receiver, uint64 OwnerKey, uint32 ScriptId, int32 Index, int32 Value,
                      FOrbitCallFrame* Frame = nullptr);
    int32 CallBlueprint(TFunctionRef<int32()> Invoke, FOrbitCallFrame* Frame = nullptr);
    static int32 CallProxy(TFunctionRef<int32()> Invoke, FOrbitCallFrame* Frame = nullptr);

    FOrbitCallFrame* ActiveFrame = nullptr;
    int32 BlueprintDepth = 0;
    bool bDispatching = false;
};
