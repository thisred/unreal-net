#include "OrbitActors.h"

#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "OrbitCallFrame.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace OrbitNative
{
namespace BlueprintProxy
{
constexpr int32 ReturnSlot = 16;
constexpr uint8 ByRef = 0x40;
constexpr uint8 Out = 0x80;

// Read and write through a temporary. A malformed frame must never partially mutate a live property.
using FCopy = bool (*)(const FProperty&, void*, FOrbitCallFrame&, int32, bool);

template <typename T>
bool CopyValue(const FProperty& Field, void* Container, FOrbitCallFrame& Frame, int32 Slot, bool bWrite)
{
    T Value{};
    if (bWrite)
    {
        if (!Frame.Get(Slot, Value))
            return false;
        Field.SetValue_InContainer(Container, &Value);
        return true;
    }
    Field.GetValue_InContainer(Container, &Value);
    return Frame.Put(Slot, Value);
}

bool CopyBool(const FProperty& Field, void* Container, FOrbitCallFrame& Frame, int32 Slot, bool bWrite)
{
    const auto& Flag = static_cast<const FBoolProperty&>(Field);
    if (Flag.IsNativeBool())
        return CopyValue<bool>(Field, Container, Frame, Slot, bWrite);
    // A bitfield may share its backing byte with unrelated flags.
    if (!bWrite)
        return Frame.Put(Slot, Flag.GetPropertyValue_InContainer(Container));
    bool Value;
    if (!Frame.Get(Slot, Value))
        return false;
    Flag.SetPropertyValue_InContainer(Container, Value);
    return true;
}

template <typename T>
bool CopyObject(const FProperty& Field, void* Container, FOrbitCallFrame& Frame, int32 Slot, bool bWrite)
{
    const auto& Property = static_cast<const FObjectProperty&>(Field);
    if (bWrite)
    {
        T* Value = nullptr;
        if constexpr (std::is_same_v<T, UActorComponent>)
        {
            if (!Frame.GetNativeComponent(Slot, Value)) return false;
        }
        else if (!Frame.Get(Slot, Value)) return false;
        if ((Value && !Value->IsA(Property.PropertyClass)) || (!Value && Field.HasAnyPropertyFlags(CPF_NonNullable)))
            return false;
        Property.SetObjectPropertyValue_InContainer(Container, Value);
        return true;
    }
    UObject* Value = Property.GetObjectPropertyValue_InContainer(Container);
    if (Value && (!IsValid(Value) || !Value->IsA(Property.PropertyClass)))
        return false;
    if constexpr (std::is_same_v<T, UActorComponent>)
        return Frame.PutNativeComponent(Slot, static_cast<UActorComponent*>(Value));
    else
    {
        if constexpr (std::is_same_v<T, AActor>)
            if (Value && !BorrowActor(static_cast<AActor*>(Value)))
                return false;
        return Frame.Put(Slot, static_cast<T*>(Value));
    }
}

// Signature codes use ScriptValueKind. Fixed struct codes disambiguate the shared struct frame slot.
FCopy FindCodec(const FProperty* Field, uint8 Kind, FStringView Constraint)
{
    if (!Field || Field->ArrayDim != 1 || Field->HasAnyPropertyFlags(CPF_Deprecated | CPF_EditorOnly))
        return nullptr;
    if (Kind >= 29 && Kind <= 31)
    {
        const auto* Object = CastField<FObjectProperty>(Field);
        if (!Object || Object->IsA<FClassProperty>() || Object->HasSetterOrGetter() || !Object->PropertyClass ||
            Constraint.IsEmpty() || !Constraint.Equals(Object->PropertyClass->GetPathName(), ESearchCase::CaseSensitive))
            return nullptr;
        if (Object->PropertyClass->IsChildOf<AActor>()) return Kind == 29 ? CopyObject<AActor> : nullptr;
        if (Object->PropertyClass->IsChildOf<UActorComponent>()) return Kind == 31 ? CopyObject<UActorComponent> : nullptr;
        return Kind == 30 ? CopyObject<UObject> : nullptr;
    }
    if (!Constraint.IsEmpty()) return nullptr;
    const auto* Struct = CastField<FStructProperty>(Field);
    switch (Kind)
    {
    case 1: return Field->IsA<FStrProperty>() ? CopyValue<FString> : nullptr;
    case 2: return Struct && Struct->Struct == TBaseStructure<FVector>::Get() ? CopyValue<FVector> : nullptr;
    case 3:
    {
        const auto* Array = CastField<FArrayProperty>(Field);
        return Array && Array->Inner->IsA<FIntProperty>() ? CopyValue<TArray<int32>> : nullptr;
    }
    case 4:
    case 9:
    {
        const auto* Object = CastField<FObjectProperty>(Field);
        if (!Object || Object->HasSetterOrGetter())
            return nullptr;
        if (Kind == 4)
            return Object->PropertyClass == AActor::StaticClass() ? CopyObject<AActor> : nullptr;
        return Object->PropertyClass == UObject::StaticClass() ? CopyObject<UObject> : nullptr;
    }
    case 6: return Field->IsA<FIntProperty>() ? CopyValue<int32> : nullptr;
    case 7: return Field->IsA<FFloatProperty>() ? CopyValue<float> : nullptr;
    case 8:
    {
        const auto* Flag = CastField<FBoolProperty>(Field);
        return Flag && (Flag->IsNativeBool() || !Flag->HasSetterOrGetter()) ? CopyBool : nullptr;
    }
    case 12:
    {
        const auto* Map = CastField<FMapProperty>(Field);
        return Map && Map->KeyProp->IsA<FIntProperty>() && Map->ValueProp->IsA<FIntProperty>()
                   ? CopyValue<TMap<int32, int32>> : nullptr;
    }
    case 13:
    {
        const auto* Set = CastField<FSetProperty>(Field);
        return Set && Set->ElementProp->IsA<FIntProperty>() ? CopyValue<TSet<int32>> : nullptr;
    }
    case 18: return Struct && Struct->Struct == TBaseStructure<FRotator>::Get() ? CopyValue<FRotator> : nullptr;
    case 19: return Struct && Struct->Struct == TBaseStructure<FTransform>::Get() ? CopyValue<FTransform> : nullptr;
    case 20: return Struct && Struct->Struct == TBaseStructure<FLinearColor>::Get() ? CopyValue<FLinearColor> : nullptr;
    case 21: return Field->IsA<FNameProperty>() ? CopyValue<FName> : nullptr;
    case 22: return Field->IsA<FTextProperty>() ? CopyValue<FText> : nullptr;
    case 23: return Struct && Struct->Struct == FGameplayTag::StaticStruct() ? CopyValue<FGameplayTag> : nullptr;
    default: return nullptr;
    }
}

bool Accessible(const FProperty& Field, bool bWrite)
{
    if (!Field.HasAnyPropertyFlags(CPF_BlueprintVisible) ||
        Field.HasAnyPropertyFlags(CPF_Parm | CPF_NativeAccessSpecifierPrivate | CPF_NativeAccessSpecifierProtected))
        return false;
    if (bWrite && Field.HasAnyPropertyFlags(CPF_BlueprintReadOnly | CPF_EditConst | CPF_EditFixedSize |
                                            CPF_Net | CPF_RepNotify | CPF_InstancedReference))
        return false;
#if WITH_METADATA
    if (Field.GetBoolMetaData(TEXT("BlueprintPrivate")) || Field.HasMetaData(TEXT("BlueprintProtected")) ||
        Field.HasMetaData(bWrite ? TEXT("BlueprintSetter") : TEXT("BlueprintGetter")))
        return false;
#endif
    return true;
}

struct FParameter
{
    const FProperty* Field = nullptr;
    FCopy Copy = nullptr;
};

bool Signature(const UFunction* Function, const FString& Name, const uint8* Kinds, const FStringView* Types,
               int32 NumArgs, FParameter* Params)
{
    const bool bReturns = Kinds[NumArgs] != 0;
    if (!IsValid(Function) || !Function->GetName().Equals(Name, ESearchCase::CaseSensitive) ||
        Function->NumParms != NumArgs + int32(bReturns) ||
        !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable) ||
        Function->HasAnyFunctionFlags(FUNC_Protected | FUNC_Private | FUNC_Static | FUNC_NetFuncFlags |
                                      FUNC_NetRequest | FUNC_NetResponse | FUNC_Delegate | FUNC_MulticastDelegate |
                                      FUNC_UbergraphFunction | FUNC_EditorOnly | FUNC_BlueprintAuthorityOnly))
        return false;
#if WITH_METADATA
    if (Function->HasMetaData(TEXT("Latent")) || Function->HasMetaData(TEXT("LatentInfo")) ||
        Function->HasMetaData(TEXT("BlueprintProtected")) || Function->HasMetaData(TEXT("BlueprintInternalUseOnly")))
        return false;
#endif
    // Iterate this implementation only. K2 can place a return pin before other output pins.
    int32 Index = 0;
    bool bFoundReturn = false;
    for (TFieldIterator<FProperty> It(Function, EFieldIterationFlags::IncludeDeprecated); It; ++It)
    {
        const FProperty* Field = *It;
        if (!Field->HasAnyPropertyFlags(CPF_Parm))
            continue;
        const bool bReturn = Field->HasAnyPropertyFlags(CPF_ReturnParm);
        if ((bReturn && (!bReturns || bFoundReturn)) || (!bReturn && Index >= NumArgs))
            return false;
        const uint8 Kind = Kinds[bReturn ? NumArgs : Index];
        const uint8 Direction = Kind & (ByRef | Out);
        const auto Flags = Field->PropertyFlags & (CPF_ReferenceParm | CPF_OutParm | CPF_ConstParm);
        if (bReturn)
        {
            if (Direction || Flags != CPF_OutParm || Field != Function->GetReturnProperty())
                return false;
            bFoundReturn = true;
        }
        else if (Direction == ByRef)
        {
            if (Flags != (CPF_ReferenceParm | CPF_OutParm))
                return false;
        }
        else if (Direction == Out)
        {
            if (Flags != CPF_OutParm)
                return false;
        }
        else if (Direction || (Flags && !(Flags & CPF_ConstParm)))
            return false;
        // Latent calls always carry FLatentActionInfo. It has no codec, even when metadata is stripped.
        const FCopy Copy = FindCodec(Field, Kind & 0x3f, Types[bReturn ? NumArgs : Index]);
        if (!Copy)
            return false;
        Params[bReturn ? ReturnSlot : Index++] = {Field, Copy};
    }
    return Index == NumArgs && bFoundReturn == bReturns;
}

int32 Call(UObject* Target, UClass* Base, const FString& Name, FName Id, const uint8* Kinds, const FStringView* Types, int32 NumArgs,
           FOrbitCallFrame& Frame)
{
    UFunction* Declared = Base->FindFunctionByName(Id);
    UFunction* Actual = Target->FindFunction(Id);
    FParameter Params[ReturnSlot + 1];
    if (!Signature(Declared, Name, Kinds, Types, NumArgs, Params) ||
        (Declared != Actual && (!IsValid(Actual) || !Actual->IsChildOf(Declared) ||
                                !Signature(Actual, Name, Kinds, Types, NumArgs, Params))))
        return -4;

    FStructOnScope Arguments(Actual);
    uint8* Data = Arguments.GetStructMemory();
    for (int32 Index = 0; Index < NumArgs; ++Index)
    {
        const auto& Param = Params[Index];
        if (!(Kinds[Index] & Out) && !Param.Copy(*Param.Field, Data, Frame, Index, true))
            return -4;
    }
    Target->ProcessEvent(Actual, Data);
    for (int32 Index = 0; Index < NumArgs; ++Index)
    {
        const auto& Param = Params[Index];
        if ((Kinds[Index] & (ByRef | Out)) && !Param.Copy(*Param.Field, Data, Frame, Index, false))
            return -4;
    }
    const auto& Result = Params[ReturnSlot];
    return !Result.Copy || Result.Copy(*Result.Field, Data, Frame, ReturnSlot, false) ? 0 : -4;
}
} // namespace BlueprintProxy

int32 CDECL BlueprintMember(uint64 Key, int32 TargetKind, const TCHAR* ClassPath, int32 PathLength,
                            int32 Op, const TCHAR* Name, int32 NameLength, const uint8* Kinds, int32 Count,
                            FOrbitCallFrame* Frame, const TCHAR* Constraints, int32 ConstraintLength)
{
    using namespace BlueprintProxy;
    int32 NullIndex;
    if (!IsInGameThread() || TargetKind < 1 || TargetKind > 3 || Op < 0 || Op > 3 ||
        !ClassPath || PathLength <= 0 || PathLength >= 2 * NAME_SIZE ||
        FStringView(ClassPath, PathLength).FindChar(0, NullIndex))
        return -2;
    UObject* Target = TargetKind == 1 ? static_cast<UObject*>(ResolveActor(Key)) :
                      TargetKind == 2 ? static_cast<UObject*>(ResolveActorComponent(Key)) : ResolveTrackedObject(Key);
    if (!IsValid(Target) || Target->IsTemplate() || Target->HasAnyFlags(RF_BeginDestroyed | RF_FinishDestroyed))
        return -1;
    const FString Path(PathLength, ClassPath);
    if (!Path.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) &&
        !Path.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
        return -4;
    UClass* Base = ResolveClassValue(Path);
    if (!Base || !IsClassValue(UObject::StaticClass(), Base) || !Target->IsA(Base) ||
        Target->GetClass()->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists) ||
        TargetKind != (Base->IsChildOf<AActor>() ? 1 : Base->IsChildOf<UActorComponent>() ? 2 : 3))
        return -4;
    if (Op == 0)
        return 0;
    if (!Frame || !Kinds || !Name || NameLength <= 0 || NameLength >= NAME_SIZE ||
        FStringView(Name, NameLength).FindChar(0, NullIndex) || Count < 1 || Count > ReturnSlot + 1 ||
        (Op != 3 && Count != 1))
        return -2;
    const FName Id(NameLength, Name, FNAME_Find);
    if (Id.IsNone())
        return -4;
    const FString Exact(NameLength, Name);
    // Empty fields correspond to unconstrained pins. The last field describes the return.
    FStringView Types[ReturnSlot + 1];
    if (ConstraintLength < 0 || ConstraintLength > Count * 2 * NAME_SIZE) return -2;
    if (ConstraintLength)
    {
        if (!Constraints) return -2;
        int32 Index = 0;
        int32 Start = 0;
        for (int32 I = 0; I <= ConstraintLength; ++I)
        {
            if (I < ConstraintLength && Constraints[I] != TEXT('|')) continue;
            if (Index >= Count) return -2;
            Types[Index++] = FStringView(Constraints + Start, I - Start);
            Start = I + 1;
        }
        if (Index != Count) return -2;
    }
    if (Op == 3)
        return Call(Target, Base, Exact, Id, Kinds, Types, Count - 1, *Frame);

    const auto* Field = FindFProperty<FProperty>(Base, Id);
    const bool bWrite = Op == 2;
    if (!Field || !Field->GetName().Equals(Exact, ESearchCase::CaseSensitive) || !Accessible(*Field, bWrite) ||
        Field != FindFProperty<FProperty>(Target->GetClass(), Id))
        return -4;
    const FCopy Copy = FindCodec(Field, Kinds[0], Types[0]);
    return Copy && Copy(*Field, Target, *Frame, 0, bWrite) ? 0 : -4;
}
} // namespace OrbitNative
