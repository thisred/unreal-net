#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace OrbitNative::ReflectedCall
{
// Resolve against the live object. Never reuse UFunction/FProperty pointers across
// module loads or Blueprint reinstancing. Check the signature before invoking any code.
inline UFunction* Resolve(UObject* Target, FName Name, int32 Count, bool Returns, bool Library = false)
{
    UFunction* Function = Target->FindFunction(Name);
    if (!Function || !Function->HasAllFunctionFlags(FUNC_Public | FUNC_Native | FUNC_BlueprintCallable) ||
        Function->HasAnyFunctionFlags(FUNC_Net | FUNC_Delegate | FUNC_EditorOnly) ||
        Function->HasAnyFunctionFlags(FUNC_Static) != Library ||
        Function->NumParms != Count + int32(Returns) || (Function->GetReturnProperty() != nullptr) != Returns)
        return nullptr;
    return Function;
}

template <typename FieldType, typename T>
bool Input(UFunction* Function, uint8* Data, FName Name, const T& Value)
{
    const auto* Field = FindFProperty<FieldType>(Function, Name);
    if (!Field || Field->ArrayDim != 1 || !Field->HasAnyPropertyFlags(CPF_Parm) ||
        Field->HasAnyPropertyFlags(CPF_ReturnParm) ||
        (Field->HasAnyPropertyFlags(CPF_OutParm) && !Field->HasAnyPropertyFlags(CPF_ConstParm)))
        return false;
    if constexpr (std::is_same_v<FieldType, FStructProperty>)
    {
        if (Field->Struct != TBaseStructure<T>::Get()) return false;
        Field->CopyCompleteValue(Field->template ContainerPtrToValuePtr<void>(Data), &Value);
    }
    else
        Field->SetPropertyValue_InContainer(Data, Value);
    return true;
}
}
