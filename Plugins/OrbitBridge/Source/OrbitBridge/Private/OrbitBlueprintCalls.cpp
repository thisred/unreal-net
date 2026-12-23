#include "OrbitBlueprintCalls.h"

#include "OrbitCallFrame.h"
#include "OrbitManagedActor.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace OrbitBlueprint
{
constexpr int32 ReturnIndex = 16;
const FName IntType(TEXT("int32"));
const FName FloatType(TEXT("float"));
const FName BoolType(TEXT("bool"));
const FName StringType(TEXT("FString"));
const FName VectorType(TEXT("FVector"));
const FName VoidType(TEXT("void"));
const FName In(TEXT("in"));
const FName Out(TEXT("out"));
const FName Ref(TEXT("ref"));

bool HasType(const FProperty* Property, FName Type)
{
    if (!Property || !Property->HasAnyPropertyFlags(CPF_Parm) || Property->ArrayDim != 1)
        return false;
    if (Type == VectorType)
    {
        const auto* Struct = CastField<FStructProperty>(Property);
        return Struct && Struct->Struct == TBaseStructure<FVector>::Get();
    }
    return (Type == IntType && Property->IsA<FIntProperty>()) ||
           (Type == FloatType && Property->IsA<FFloatProperty>()) ||
           (Type == BoolType && Property->IsA<FBoolProperty>()) ||
           (Type == StringType && Property->IsA<FStrProperty>());
}

bool HasDirection(const FProperty* Property, FName Direction)
{
    const EPropertyFlags Flags =
        Property->PropertyFlags & (CPF_ReferenceParm | CPF_OutParm | CPF_ReturnParm | CPF_ConstParm);
    if (Direction == In)
        return Flags == CPF_None || Flags == CPF_ConstParm || Flags == (CPF_ConstParm | CPF_ReferenceParm);
    if (Direction == Ref)
        return Flags == (CPF_ReferenceParm | CPF_OutParm);
    return Direction == Out && Flags == CPF_OutParm;
}

// Only called after MatchesFrame has checked the reflected type, including the exact vector struct.
bool WriteInput(const FOrbitCallFrame& Frame, int32 Index, const FProperty* Property, uint8* Data)
{
    if (const auto* Flag = CastField<FBoolProperty>(Property))
    {
        bool Value;
        if (!Frame.Get(Index, Value))
            return false;
        Flag->SetPropertyValue_InContainer(Data, Value);
        return true;
    }
    if (Property->IsA<FIntProperty>())
        return Frame.Get(Index, *Property->ContainerPtrToValuePtr<int32>(Data));
    if (Property->IsA<FFloatProperty>())
        return Frame.Get(Index, *Property->ContainerPtrToValuePtr<float>(Data));
    if (Property->IsA<FStrProperty>())
        return Frame.Get(Index, *Property->ContainerPtrToValuePtr<FString>(Data));
    return Frame.Get(Index, *Property->ContainerPtrToValuePtr<FVector>(Data));
}

bool ReadOutput(FOrbitCallFrame& Frame, int32 Index, const FProperty* Property, const uint8* Data)
{
    if (const auto* Flag = CastField<FBoolProperty>(Property))
        return Frame.Put(Index, Flag->GetPropertyValue_InContainer(Data));
    if (Property->IsA<FIntProperty>())
        return Frame.Put(Index, *Property->ContainerPtrToValuePtr<int32>(Data));
    if (Property->IsA<FFloatProperty>())
        return Frame.Put(Index, *Property->ContainerPtrToValuePtr<float>(Data));
    if (Property->IsA<FStrProperty>())
        return Frame.Put(Index, *Property->ContainerPtrToValuePtr<FString>(Data));
    return Frame.Put(Index, *Property->ContainerPtrToValuePtr<FVector>(Data));
}
}

bool FOrbitBlueprintFunction::MatchesFrame(const UFunction* Function) const
{
    using namespace OrbitBlueprint;
    const bool bHasReturn = Result != VoidType;
    if (!Function || Function->GetFName() != Name || Parameters.Num() > ReturnIndex ||
        Function->NumParms != Parameters.Num() + int32(bHasReturn) ||
        !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable))
        return false;
    for (const FOrbitBlueprintParameter& Param : Parameters)
    {
        const auto* Property = FindFProperty<FProperty>(Function, Param.Name);
        if (!HasType(Property, Param.Type) || !HasDirection(Property, Param.Direction))
            return false;
    }
    const auto* Return = Function->GetReturnProperty();
    return bHasReturn ? HasType(Return, Result) : !Return;
}

int32 AOrbitBlueprintActor::InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame)
{
    using namespace OrbitBlueprint;
    if (!IsInGameThread())
        return -2;
    const auto* Defaults = FindScriptDefaults();
    if (!Defaults || !Defaults->ManagedFunctionSlots.IsValidIndex(Slot))
        return -2;
    const auto& Entry = Defaults->ManagedFunctionSlots[Slot];
    UFunction* Target = FindFunction(Entry.Name);
    if (!Entry.bEvent || Entry.Result.IsNone() || !Entry.MatchesFrame(Target))
        return -2;

    // K2 groups outputs after inputs. Resolve by name on the current override after reinstancing.
    FStructOnScope Arguments(Target);
    uint8* Data = Arguments.GetStructMemory();
    for (int32 Index = 0; Index < Entry.Parameters.Num(); ++Index)
    {
        const auto& Param = Entry.Parameters[Index];
        if (Param.Direction != Out && !WriteInput(Frame, Index, FindFProperty<FProperty>(Target, Param.Name), Data))
            return -2;
    }
    ProcessEvent(Target, Data);
    for (int32 Index = 0; Index < Entry.Parameters.Num(); ++Index)
    {
        const auto& Param = Entry.Parameters[Index];
        if (Param.Direction != In && !ReadOutput(Frame, Index, FindFProperty<FProperty>(Target, Param.Name), Data))
            return -2;
    }
    if (Entry.Result != VoidType && !ReadOutput(Frame, ReturnIndex, Target->GetReturnProperty(), Data))
        return -2;
    return 0;
}

FOrbitBlueprintPacket AOrbitBlueprintActor::DispatchManagedFrame(FName Method,
                                                                 const TArray<FOrbitBlueprintValue>& Inputs)
{
    if (!IsInGameThread())
        return {};
    FOrbitBlueprintPacket Packet;
    if (!TryDispatchFrame(Method, Inputs, Packet))
    {
        PreserveScriptFailure(-2);
        return {};
    }
    return Packet;
}

bool AOrbitBlueprintActor::TryDispatchFrame(FName Method, const TArray<FOrbitBlueprintValue>& Inputs,
                                            FOrbitBlueprintPacket& Packet)
{
    using namespace OrbitBlueprint;
    const auto* Defaults = FindScriptDefaults();
    if (!Defaults)
        return false;
    const int32 Slot = Defaults->ManagedFunctionSlots.IndexOfByPredicate(
        [Method](const FOrbitBlueprintFunction& Entry)
        { return Entry.Name == Method && Entry.bDispatch && !Entry.Result.IsNone(); });
    if (Slot == INDEX_NONE)
        return false;
    const auto& Entry = Defaults->ManagedFunctionSlots[Slot];
    if (Entry.Parameters.Num() > ReturnIndex)
        return false;
    FOrbitCallFrame Frame;
    int32 Input = 0;
    for (int32 Index = 0; Index < Entry.Parameters.Num(); ++Index)
    {
        const auto& Param = Entry.Parameters[Index];
        if (Param.Direction == Out)
            continue;
        if (!Inputs.IsValidIndex(Input) || Inputs[Input].Kind != Param.Type || !Inputs[Input].Put(Frame, Index))
            return false;
        ++Input;
    }
    if (Input != Inputs.Num() || CallScriptFrame(Slot, Frame) != 0)
        return false;

    Packet.Values.SetNum(Entry.Result == VoidType ? Entry.Parameters.Num() : ReturnIndex + 1);
    for (int32 Index = 0; Index < Entry.Parameters.Num(); ++Index)
    {
        const auto& Param = Entry.Parameters[Index];
        if (Param.Direction != In && !Packet.Values[Index].Get(Frame, Index, Param.Type))
            return false;
    }
    if (Entry.Result != VoidType && !Packet.Values[ReturnIndex].Get(Frame, ReturnIndex, Entry.Result))
        return false;
    return true;
}

bool FOrbitBlueprintValue::Put(FOrbitCallFrame& Frame, int32 Index) const
{
    if (Kind == OrbitBlueprint::IntType)
        return Frame.Put(Index, Integer);
    if (Kind == OrbitBlueprint::FloatType)
        return Frame.Put(Index, Number);
    if (Kind == OrbitBlueprint::BoolType)
        return Frame.Put(Index, Boolean);
    if (Kind == OrbitBlueprint::StringType)
        return Frame.Put(Index, String);
    if (Kind == OrbitBlueprint::VectorType)
        return Frame.Put(Index, Vector);
    return false;
}

bool FOrbitBlueprintValue::Get(const FOrbitCallFrame& Frame, int32 Index, FName Type)
{
    Kind = Type;
    if (Kind == OrbitBlueprint::IntType)
        return Frame.Get(Index, Integer);
    if (Kind == OrbitBlueprint::FloatType)
        return Frame.Get(Index, Number);
    if (Kind == OrbitBlueprint::BoolType)
        return Frame.Get(Index, Boolean);
    if (Kind == OrbitBlueprint::StringType)
        return Frame.Get(Index, String);
    if (Kind == OrbitBlueprint::VectorType)
        return Frame.Get(Index, Vector);
    return false;
}

const FOrbitBlueprintValue* FOrbitBlueprintPacket::Find(int32 Index, FName Kind) const
{
    return Values.IsValidIndex(Index) && Values[Index].Kind == Kind ? &Values[Index] : nullptr;
}

FOrbitBlueprintValue UOrbitBlueprintCalls::PackInt(int32 Value)
{
    FOrbitBlueprintValue Input;
    Input.Kind = OrbitBlueprint::IntType;
    Input.Integer = Value;
    return Input;
}

int32 UOrbitBlueprintCalls::ReadInt(const FOrbitBlueprintPacket& Packet, int32 Index)
{
    const auto* Value = Packet.Find(Index, OrbitBlueprint::IntType);
    return Value ? Value->Integer : 0;
}

void UOrbitBlueprintCalls::AssignInt(int32& Target, const FOrbitBlueprintPacket& Packet, int32 Index)
{
    if (const auto* Value = Packet.Find(Index, OrbitBlueprint::IntType))
        Target = Value->Integer;
}

FOrbitBlueprintValue UOrbitBlueprintCalls::PackFloat(float Value)
{
    FOrbitBlueprintValue Input;
    Input.Kind = OrbitBlueprint::FloatType;
    Input.Number = Value;
    return Input;
}

float UOrbitBlueprintCalls::ReadFloat(const FOrbitBlueprintPacket& Packet, int32 Index)
{
    const auto* Value = Packet.Find(Index, OrbitBlueprint::FloatType);
    return Value ? Value->Number : 0.0f;
}

void UOrbitBlueprintCalls::AssignFloat(float& Target, const FOrbitBlueprintPacket& Packet, int32 Index)
{
    if (const auto* Value = Packet.Find(Index, OrbitBlueprint::FloatType))
        Target = Value->Number;
}

FOrbitBlueprintValue UOrbitBlueprintCalls::PackBool(bool Value)
{
    FOrbitBlueprintValue Input;
    Input.Kind = OrbitBlueprint::BoolType;
    Input.Boolean = Value;
    return Input;
}

bool UOrbitBlueprintCalls::ReadBool(const FOrbitBlueprintPacket& Packet, int32 Index)
{
    const auto* Value = Packet.Find(Index, OrbitBlueprint::BoolType);
    return Value ? Value->Boolean : false;
}

void UOrbitBlueprintCalls::AssignBool(bool& Target, const FOrbitBlueprintPacket& Packet, int32 Index)
{
    if (const auto* Value = Packet.Find(Index, OrbitBlueprint::BoolType))
        Target = Value->Boolean;
}

FOrbitBlueprintValue UOrbitBlueprintCalls::PackString(const FString& Value)
{
    FOrbitBlueprintValue Input;
    Input.Kind = OrbitBlueprint::StringType;
    Input.String = Value;
    return Input;
}

FString UOrbitBlueprintCalls::ReadString(const FOrbitBlueprintPacket& Packet, int32 Index)
{
    const auto* Value = Packet.Find(Index, OrbitBlueprint::StringType);
    return Value ? Value->String : FString();
}

void UOrbitBlueprintCalls::AssignString(FString& Target, const FOrbitBlueprintPacket& Packet, int32 Index)
{
    if (const auto* Value = Packet.Find(Index, OrbitBlueprint::StringType))
        Target = Value->String;
}

FOrbitBlueprintValue UOrbitBlueprintCalls::PackVector(const FVector& Value)
{
    FOrbitBlueprintValue Input;
    Input.Kind = OrbitBlueprint::VectorType;
    Input.Vector = Value;
    return Input;
}

FVector UOrbitBlueprintCalls::ReadVector(const FOrbitBlueprintPacket& Packet, int32 Index)
{
    const auto* Value = Packet.Find(Index, OrbitBlueprint::VectorType);
    return Value ? Value->Vector : FVector::ZeroVector;
}

void UOrbitBlueprintCalls::AssignVector(FVector& Target, const FOrbitBlueprintPacket& Packet, int32 Index)
{
    if (const auto* Value = Packet.Find(Index, OrbitBlueprint::VectorType))
        Target = Value->Vector;
}
