#include "OrbitBlueprintCalls.h"

#include "Components/ActorComponent.h"
#include "Misc/EngineVersionComparison.h"
#include "OrbitBlueprintBinding.h"
#include "OrbitCallFrame.h"
#include "OrbitManagedActor.h"
#include "OrbitManagedObject.h"
#include "OrbitScriptBuffer.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace OrbitBlueprint
{
constexpr int32 ReturnIndex = 16;
const FName IntType(TEXT("int32"));
const FName FloatType(TEXT("float"));
const FName BoolType(TEXT("bool"));
const FName StringType(TEXT("FString"));
const FName NameType(TEXT("FName"));
const FName TextType(TEXT("FText"));
const FName VectorType(TEXT("FVector"));
const FName VoidType(TEXT("void"));
const FName ActorType(TEXT("AActor*"));
const FName ObjectType(TEXT("UObject*"));
const FName ArrayType(TEXT("TArray<int32>"));
const FName MapType(TEXT("TMap<int32,int32>"));
const FName SetType(TEXT("TSet<int32>"));
const FName EnumType(TEXT("Enum"));
const FName In(TEXT("in"));
const FName Out(TEXT("out"));
const FName Ref(TEXT("ref"));

const FName StructKind(TEXT("Struct"));
const FName StructArrayKind(TEXT("StructArray"));
const FName ReferenceKind(TEXT("ManagedReference"));
const FName ClassReferenceKind(TEXT("ManagedClassReference"));
const FName SoftObjectKind(TEXT("ManagedSoftObject"));
const FName SoftClassKind(TEXT("ManagedSoftClass"));

FName ReferenceType(FName Type)
{
    const FString Name = Type.ToString();
    if (Name.StartsWith(TEXT("TSoftObjectPtr<")))
        return SoftObjectKind;
    if (Name.StartsWith(TEXT("TSoftClassPtr<")))
        return SoftClassKind;
    return Name.StartsWith(TEXT("TSubclassOf<")) ? ClassReferenceKind : ReferenceKind;
}

uint8 SoftKind(FName Kind)
{
    return Kind == SoftObjectKind ? FOrbitSoftType::ObjectKind : Kind == SoftClassKind ? FOrbitSoftType::ClassKind : 0;
}

FName SoftPacketKind(FOrbitSoftType Type)
{
    return Type.Kind == FOrbitSoftType::ClassKind ? SoftClassKind : SoftObjectKind;
}

bool UsesContainer(FName Type)
{
    if (Type == IntType || Type == FloatType || Type == BoolType || Type == StringType || Type == VectorType ||
        Type == NameType || Type == TextType || Type == ActorType || Type == ObjectType ||
        Type == ArrayType || Type == MapType || Type == SetType)
        return false;
    const FString Name = Type.ToString();
    return Name.StartsWith(TEXT("TMap<")) || Name.StartsWith(TEXT("TSet<")) || Name.StartsWith(TEXT("TArray<"));
}

bool IsStructArray(FName Type)
{
    return Type.ToString().StartsWith(TEXT("TArray<"));
}

// A Blueprint's generated name may change between previews and cooked assets.
// Match the exact class first, then build the same local tag as the container codec.
UClass* ManagedReference(const FProperty* Property)
{
    if (const auto* Array = CastField<FArrayProperty>(Property))
        Property = Array->Inner;
    else if (const auto* Map = CastField<FMapProperty>(Property))
        Property = Map->ValueProp;
    else if (const auto* Set = CastField<FSetProperty>(Property))
        Property = Set->ElementProp;
    const auto* Field = CastField<FObjectProperty>(Property);
    UClass* Type = Field ? Field->PropertyClass.Get() : nullptr;
    if (!Type || Type == AActor::StaticClass() || Type == UObject::StaticClass())
        return nullptr;
    return FOrbitScriptBuffer::IsManagedActorClass(Type) || FOrbitScriptBuffer::IsManagedComponentClass(Type) ||
                   Type->ImplementsInterface(UOrbitObjectBinding::StaticClass())
               ? Type
               : nullptr;
}

FName PacketType(FName Type, const UClass* ReferenceClass)
{
    if (!ReferenceClass)
        return Type;
    if (!UsesContainer(Type))
        return ReferenceType(Type);
    const FString Name = Type.ToString();
    int32 Separator;
    if (!Name.FindLastChar(TEXT(','), Separator) && !Name.FindLastChar(TEXT('<'), Separator))
        return NAME_None;
    const FString Tag = Name.Left(Separator + 1) + (ReferenceClass->IsChildOf(AActor::StaticClass()) ? TEXT("A") : TEXT("U")) +
                        ReferenceClass->GetName() + TEXT("*>");
    return Tag.Len() < NAME_SIZE ? FName(*Tag) : NAME_None;
}

// Frame slots use different handles for Actors, components and tracked UObjects.
// Dispatch by the declared class, since even a null value needs the correct handle kind.
bool PutReference(FOrbitCallFrame& Frame, int32 Index, const UClass* Class, UObject* Value)
{
    if (!Class || (Value && !Value->IsA(Class)))
        return false;
    if (Class->IsChildOf(AActor::StaticClass()))
        return Frame.Put(Index, Cast<AActor>(Value));
    if (FOrbitScriptBuffer::IsManagedComponentClass(Class))
        return Frame.Put(Index, Cast<UActorComponent>(Value));
    return Frame.Put(Index, Value);
}

bool GetReference(const FOrbitCallFrame& Frame, int32 Index, const UClass* Class, UObject*& Value)
{
    if (!Class)
        return false;
    if (Class->IsChildOf(AActor::StaticClass()))
    {
        AActor* Actor = nullptr;
        if (!Frame.Get(Index, Actor))
            return false;
        Value = Actor;
    }
    else if (FOrbitScriptBuffer::IsManagedComponentClass(Class))
    {
        UActorComponent* Component = nullptr;
        if (!Frame.Get(Index, Component))
            return false;
        Value = Component;
    }
    else if (!Frame.Get(Index, Value))
        return false;
    return !Value || Value->IsA(Class);
}

UScriptStruct* StructType(const FProperty* Property)
{
    if (const auto* Array = CastField<FArrayProperty>(Property))
        Property = Array->Inner;
    const auto* Field = CastField<FStructProperty>(Property);
    return Field && Field->Struct != TBaseStructure<FVector>::Get() ? Field->Struct.Get() : nullptr;
}

bool HasType(const FProperty* Property, FName Type, const FOrbitBlueprintEnum& Enum, UScriptStruct* Structure,
             const UClass* ReferenceClass)
{
    if (!Property || !Property->HasAnyPropertyFlags(CPF_Parm) || Property->ArrayDim != 1)
        return false;
    if (Structure)
        return StructType(Property) == Structure && Property->IsA<FArrayProperty>() == IsStructArray(Type);
    if (const auto* Soft = CastField<FSoftObjectProperty>(Property))
    {
        const FOrbitSoftType Target = FOrbitSoftType::FromProperty(*Soft);
        return ReferenceClass && ReferenceClass == Target.Base && ReferenceType(Type) == SoftPacketKind(Target);
    }
    if (const auto* Picker = CastField<FClassProperty>(Property))
        return ReferenceClass && ReferenceType(Type) == ClassReferenceKind && Picker->MetaClass == ReferenceClass;
    if (ReferenceClass && ReferenceType(Type) != ReferenceKind)
        return false;
    if (Enum.Type)
    {
        const auto* Byte = CastField<FByteProperty>(Property);
        return Byte && Byte->Enum == Enum.Type;
    }
    if (UsesContainer(Type))
    {
        const FName Expected = PacketType(Type, ReferenceClass);
        return !Expected.IsNone() && ManagedReference(Property) == ReferenceClass &&
               FOrbitScriptBuffer::ContainerType(Property) == Expected;
    }
    if (ReferenceClass)
        return Property->IsA<FObjectProperty>() && ManagedReference(Property) == ReferenceClass;
    if (Type == MapType)
    {
        const auto* Map = CastField<FMapProperty>(Property);
        return Map && Map->KeyProp->IsA<FIntProperty>() && Map->ValueProp->IsA<FIntProperty>();
    }
    if (Type == SetType)
    {
        const auto* Set = CastField<FSetProperty>(Property);
        return Set && Set->ElementProp->IsA<FIntProperty>();
    }
    if (Type == ArrayType)
    {
        const auto* Array = CastField<FArrayProperty>(Property);
        return Array && Array->Inner->IsA<FIntProperty>();
    }
    if (Type == ActorType || Type == ObjectType)
    {
        const auto* Object = CastField<FObjectProperty>(Property);
        return Object && Object->PropertyClass == (Type == ActorType ? AActor::StaticClass() : UObject::StaticClass());
    }
    if (Type == VectorType)
    {
        const auto* Struct = CastField<FStructProperty>(Property);
        return Struct && Struct->Struct == TBaseStructure<FVector>::Get();
    }
    return (Type == IntType && Property->IsA<FIntProperty>()) ||
           (Type == FloatType && Property->IsA<FFloatProperty>()) ||
           (Type == BoolType && Property->IsA<FBoolProperty>()) ||
           (Type == NameType && Property->IsA<FNameProperty>()) ||
           (Type == TextType && Property->IsA<FTextProperty>()) ||
           (Type == StringType && Property->IsA<FStrProperty>());
}

bool HasDirection(const FProperty* Property, FName Direction)
{
    const EPropertyFlags Flags =
        Property->PropertyFlags & (CPF_ReferenceParm | CPF_OutParm | CPF_ReturnParm | CPF_ConstParm);
    if (Direction == In)
        return Flags == CPF_None || Flags == CPF_ConstParm || Flags == (CPF_ConstParm | CPF_ReferenceParm) ||
               ((Property->IsA<FArrayProperty>() || Property->IsA<FMapProperty>() || Property->IsA<FSetProperty>()) &&
                Flags == (CPF_ConstParm | CPF_ReferenceParm | CPF_OutParm));
    if (Direction == Ref)
        return Flags == (CPF_ReferenceParm | CPF_OutParm);
    return Direction == Out && Flags == CPF_OutParm;
}

// Only called after MatchesFrame has checked the reflected type, including the exact vector struct.
bool WriteInput(const FOrbitCallFrame& Frame, int32 Index, const FProperty* Property, uint8* Data,
                const FOrbitBlueprintEnum& Enum)
{
    if (Enum.Type)
    {
        uint8 Ordinal;
        if (!Enum.Get(Frame, Index, Ordinal))
            return false;
        CastFieldChecked<FByteProperty>(Property)->SetPropertyValue_InContainer(Data, Ordinal);
        return true;
    }
    if (auto* Type = StructType(Property))
        return Frame.GetStruct(Index, Type, Property->IsA<FArrayProperty>(),
                               Property->ContainerPtrToValuePtr<void>(Data));
    if (!FOrbitScriptBuffer::ContainerType(Property).IsNone())
        return Frame.GetContainer(Index, Property, Property->ContainerPtrToValuePtr<void>(Data));
    if (Property->IsA<FArrayProperty>())
        return Frame.Get(Index, *Property->ContainerPtrToValuePtr<TArray<int32>>(Data));
    if (Property->IsA<FMapProperty>())
        return Frame.Get(Index, *Property->ContainerPtrToValuePtr<TMap<int32, int32>>(Data));
    if (Property->IsA<FSetProperty>())
        return Frame.Get(Index, *Property->ContainerPtrToValuePtr<TSet<int32>>(Data));
    if (const auto* Soft = CastField<FSoftObjectProperty>(Property))
    {
        FString Path;
        if (!Frame.GetSoftValue(Index, FOrbitSoftType::FromProperty(*Soft), Path))
            return false;
        Soft->SetPropertyValue_InContainer(Data, FSoftObjectPtr(FSoftObjectPath(Path)));
        return true;
    }
    if (const auto* Picker = CastField<FClassProperty>(Property))
    {
        UClass* Value = nullptr;
        if (!Frame.GetClassValue(Index, Picker->MetaClass.Get(), Value))
            return false;
        Picker->SetObjectPropertyValue_InContainer(Data, Value);
        return true;
    }
    if (const auto* Object = CastField<FObjectProperty>(Property))
    {
        UObject* Value = nullptr;
        if (!GetReference(Frame, Index, Object->PropertyClass, Value))
            return false;
        Object->SetObjectPropertyValue_InContainer(Data, Value);
        return true;
    }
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
    if (Property->IsA<FNameProperty>())
        return Frame.Get(Index, *Property->ContainerPtrToValuePtr<FName>(Data));
    if (Property->IsA<FTextProperty>())
        return Frame.Get(Index, *Property->ContainerPtrToValuePtr<FText>(Data));
    return Frame.Get(Index, *Property->ContainerPtrToValuePtr<FVector>(Data));
}

bool ReadOutput(FOrbitCallFrame& Frame, int32 Index, const FProperty* Property, const uint8* Data,
                const FOrbitBlueprintEnum& Enum)
{
    if (Enum.Type)
        return Enum.Put(Frame, Index, CastFieldChecked<FByteProperty>(Property)->GetPropertyValue_InContainer(Data));
    if (auto* Type = StructType(Property))
        return Frame.PutStruct(Index, Type, Property->IsA<FArrayProperty>(),
                               Property->ContainerPtrToValuePtr<void>(Data));
    if (!FOrbitScriptBuffer::ContainerType(Property).IsNone())
        return Frame.PutContainer(Index, Property, Property->ContainerPtrToValuePtr<void>(Data));
    if (Property->IsA<FArrayProperty>())
        return Frame.Put(Index, *Property->ContainerPtrToValuePtr<TArray<int32>>(Data));
    if (Property->IsA<FMapProperty>())
        return Frame.Put(Index, *Property->ContainerPtrToValuePtr<TMap<int32, int32>>(Data));
    if (Property->IsA<FSetProperty>())
        return Frame.Put(Index, *Property->ContainerPtrToValuePtr<TSet<int32>>(Data));
    if (const auto* Soft = CastField<FSoftObjectProperty>(Property))
        return Frame.PutSoftValue(Index, FOrbitSoftType::FromProperty(*Soft),
                                  Soft->GetPropertyValue_InContainer(Data).ToSoftObjectPath().ToString());
    if (const auto* Picker = CastField<FClassProperty>(Property))
        return Frame.PutClassValue(Index, Picker->MetaClass.Get(),
                                   Cast<UClass>(Picker->GetObjectPropertyValue_InContainer(Data)));
    if (const auto* Object = CastField<FObjectProperty>(Property))
    {
        UObject* Value = Object->GetObjectPropertyValue_InContainer(Data);
        return PutReference(Frame, Index, Object->PropertyClass, Value);
    }
    if (const auto* Flag = CastField<FBoolProperty>(Property))
        return Frame.Put(Index, Flag->GetPropertyValue_InContainer(Data));
    if (Property->IsA<FIntProperty>())
        return Frame.Put(Index, *Property->ContainerPtrToValuePtr<int32>(Data));
    if (Property->IsA<FFloatProperty>())
        return Frame.Put(Index, *Property->ContainerPtrToValuePtr<float>(Data));
    if (Property->IsA<FStrProperty>())
        return Frame.Put(Index, *Property->ContainerPtrToValuePtr<FString>(Data));
    if (Property->IsA<FNameProperty>())
        return Frame.Put(Index, *Property->ContainerPtrToValuePtr<FName>(Data));
    if (Property->IsA<FTextProperty>())
        return Frame.Put(Index, *Property->ContainerPtrToValuePtr<FText>(Data));
    return Frame.Put(Index, *Property->ContainerPtrToValuePtr<FVector>(Data));
}
}

bool FOrbitBlueprintEnum::Put(FOrbitCallFrame& Frame, int32 Index, uint8 Ordinal) const
{
    return Type && Values.IsValidIndex(Ordinal) && Frame.PutMappedEnum(Index, Values[Ordinal]);
}

bool FOrbitBlueprintEnum::Get(const FOrbitCallFrame& Frame, int32 Index, uint8& Ordinal) const
{
    uint8 Value;
    if (!Type || !Frame.GetMappedEnum(Index, Value))
        return false;
    const int32 Position = Values.IndexOfByKey(Value);
    if (Position == INDEX_NONE || Position >= MAX_uint8)
        return false;
    Ordinal = static_cast<uint8>(Position);
    return true;
}

bool FOrbitBlueprintFunction::MatchesDelegate(const FMulticastDelegateProperty* Property) const
{
    return bDelegate && Property && Property->GetFName() == Name &&
           Property->HasAllPropertyFlags(CPF_BlueprintAssignable | CPF_BlueprintCallable) &&
           MatchesFrame(Property->SignatureFunction);
}

bool FOrbitBlueprintFunction::MatchesFrame(const UFunction* Function, TArrayView<const FProperty*> Fields) const
{
    using namespace OrbitBlueprint;
    const bool bHasReturn = Result != VoidType;
    if (!Function || (!bDelegate && Function->GetFName() != Name) || Parameters.Num() > ReturnIndex ||
        (!Fields.IsEmpty() && Fields.Num() < Parameters.Num()) ||
        Function->NumParms != Parameters.Num() + int32(bHasReturn) ||
        !Function->HasAnyFunctionFlags(bDelegate ? FUNC_Delegate : FUNC_BlueprintCallable))
        return false;
    for (int32 Index = 0; Index < Parameters.Num(); ++Index)
    {
        const auto& Param = Parameters[Index];
        const auto* Property = FindFProperty<FProperty>(Function, Param.Name);
        if (!HasType(Property, Param.Type, Param.Enum, Param.Structure, Param.ReferenceClass) ||
            !HasDirection(Property, Param.Direction))
            return false;
        if (!Fields.IsEmpty())
            Fields[Index] = Property;
    }
    const auto* Return = Function->GetReturnProperty();
    return bHasReturn ? HasType(Return, Result, ResultEnum, ResultStructure, ResultReferenceClass) : !Return;
}

int32 FOrbitBlueprintBinding::Broadcast(UObject* Instance, const FOrbitBlueprintFunction& Entry,
                                        const FOrbitCallFrame& Frame)
{
    const auto* Property = FindFProperty<FMulticastDelegateProperty>(Instance->GetClass(), Entry.Name);
    if (!Entry.MatchesDelegate(Property))
        return -2;
    const auto* List = Property->GetMulticastDelegate(Property->ContainerPtrToValuePtr<void>(Instance));
    if (!List || !List->IsBound())
        return 0;
    UFunction* Signature = Property->SignatureFunction;
    FStructOnScope Arguments(Signature);
    uint8* Data = Arguments.GetStructMemory();
    for (int32 Index = 0; Index < Entry.Parameters.Num(); ++Index)
    {
        const auto& Param = Entry.Parameters[Index];
        if (!OrbitBlueprint::WriteInput(Frame, Index, FindFProperty<FProperty>(Signature, Param.Name), Data,
                                        Param.Enum))
            return -2;
    }
#if UE_VERSION_OLDER_THAN(5, 8, 0)
    List->ProcessMulticastDelegate<UObject>(Data);
#else
    List->ProcessDelegate<UObject>(Data);
#endif
    return 0;
}

int32 FOrbitBlueprintBinding::InvokeBlueprintFrame(UObject* Instance, const FOrbitBlueprintFunction& Entry,
                                                   FOrbitCallFrame& Frame)
{
    using namespace OrbitBlueprint;
    if (Entry.bDelegate)
        return Broadcast(Instance, Entry, Frame);
    UFunction* Target = Instance->FindFunction(Entry.Name);
    // K2 reorders outputs. Keep this override's validated fields only for this synchronous call.
    const FProperty* Fields[ReturnIndex];
    if (!Entry.bEvent || Entry.Result.IsNone() || !Entry.MatchesFrame(Target, Fields))
        return -2;

    FStructOnScope Arguments(Target);
    uint8* Data = Arguments.GetStructMemory();
    for (int32 Index = 0; Index < Entry.Parameters.Num(); ++Index)
    {
        const auto& Param = Entry.Parameters[Index];
        if (Param.Direction != Out && !WriteInput(Frame, Index, Fields[Index], Data, Param.Enum))
            return -2;
    }
    Instance->ProcessEvent(Target, Data);
    for (int32 Index = 0; Index < Entry.Parameters.Num(); ++Index)
    {
        const auto& Param = Entry.Parameters[Index];
        if (Param.Direction != In && !ReadOutput(Frame, Index, Fields[Index], Data, Param.Enum))
            return -2;
    }
    if (Entry.Result != VoidType &&
        !ReadOutput(Frame, ReturnIndex, Target->GetReturnProperty(), Data, Entry.ResultEnum))
        return -2;
    return 0;
}

bool FOrbitBlueprintBinding::TryDispatchFrame(UObject* Instance, const TArray<FOrbitBlueprintFunction>& Functions,
                                              FName Method, const TArray<FOrbitBlueprintValue>& Inputs,
                                              FOrbitBlueprintPacket& Packet,
                                              TFunctionRef<int32(int32, FOrbitCallFrame&)> CallManaged)
{
    using namespace OrbitBlueprint;
    const int32 Slot = Functions.IndexOfByPredicate(
        [Method](const FOrbitBlueprintFunction& Entry)
        { return Entry.Name == Method && Entry.bDispatch && !Entry.Result.IsNone(); });
    if (Slot == INDEX_NONE)
        return false;
    const auto& Entry = Functions[Slot];
    if (Entry.Parameters.Num() > ReturnIndex)
        return false;
    FOrbitCallFrame Frame;
    int32 Input = 0;
    for (int32 Index = 0; Index < Entry.Parameters.Num(); ++Index)
    {
        const auto& Param = Entry.Parameters[Index];
        if (Param.Direction == Out)
            continue;
        if (!Inputs.IsValidIndex(Input) || !Inputs[Input].Put(Frame, Index, Param))
            return false;
        ++Input;
    }
    if (Input != Inputs.Num() || CallManaged(Slot, Frame) != 0)
        return false;

    Packet.OutputMask = Entry.Result == VoidType ? 0u : (1u << ReturnIndex);
    for (int32 Index = 0; Index < Entry.Parameters.Num(); ++Index)
        if (Entry.Parameters[Index].Direction != In)
            Packet.OutputMask |= 1u << Index;
    Packet.Values.Reserve(FMath::CountBits(Packet.OutputMask));
    auto ReadSlot = [&](int32 Index, FName Type, const FOrbitBlueprintEnum& Enum, UScriptStruct* Structure,
                        UClass* ReferenceClass)
    {
        auto& Value = Packet.Values.AddDefaulted_GetRef();
        Value.ReferenceClass = ReferenceClass;
        if (ReferenceClass && !UsesContainer(Type))
        {
            Value.Kind = ReferenceType(Type);
            if (const uint8 Kind = SoftKind(Value.Kind))
                return Frame.GetSoftValue(Index, {ReferenceClass, Kind}, Value.String);
            if (Value.Kind == ClassReferenceKind)
            {
                UClass* Class = nullptr;
                if (!Frame.GetClassValue(Index, ReferenceClass, Class))
                    return false;
                Value.Object = Class;
                return true;
            }
            UObject* Object = nullptr;
            if (!GetReference(Frame, Index, ReferenceClass, Object))
                return false;
            Value.Object = Object;
            return true;
        }
        if (Structure || !UsesContainer(Type))
            return Value.Get(Frame, Index, Type, Enum, Structure);
        UFunction* Target = Instance->FindFunction(Entry.Name);
        if (!Target)
            return false;
        const auto* Property = Index == ReturnIndex ? Target->GetReturnProperty()
                                                    : FindFProperty<FProperty>(Target, Entry.Parameters[Index].Name);
        Value.Kind = PacketType(Type, ReferenceClass);
        return !Value.Kind.IsNone() && ManagedReference(Property) == ReferenceClass &&
               FOrbitScriptBuffer::ContainerType(Property) == Value.Kind &&
               Frame.GetContainerPayload(Index, Property, Value.Payload);
    };
    for (int32 Index = 0; Index < Entry.Parameters.Num(); ++Index)
    {
        const auto& Param = Entry.Parameters[Index];
        if (Param.Direction != In && !ReadSlot(Index, Param.Type, Param.Enum, Param.Structure, Param.ReferenceClass))
            return false;
    }
    if (Entry.Result != VoidType &&
        !ReadSlot(ReturnIndex, Entry.Result, Entry.ResultEnum, Entry.ResultStructure, Entry.ResultReferenceClass))
        return false;
    return true;
}

bool FOrbitBlueprintValue::Put(FOrbitCallFrame& Frame, int32 Index, const FOrbitBlueprintParameter& Param) const
{
    if (Param.Structure)
    {
        const bool bArray = OrbitBlueprint::IsStructArray(Param.Type);
        return Structure == Param.Structure &&
               Kind == (bArray ? OrbitBlueprint::StructArrayKind : OrbitBlueprint::StructKind) &&
               Frame.PutPayload(Index, Structure, bArray, Payload);
    }
    if (Param.Enum.Type)
        return Kind == OrbitBlueprint::EnumType && Param.Enum.Put(Frame, Index, Byte);
    if (ReferenceClass != Param.ReferenceClass || Kind != OrbitBlueprint::PacketType(Param.Type, ReferenceClass))
        return false;
    if (const uint8 Soft = OrbitBlueprint::SoftKind(Kind))
        return Frame.PutSoftValue(Index, {ReferenceClass.Get(), Soft}, String);
    if (Kind == OrbitBlueprint::ClassReferenceKind)
        return (!Object || Object->IsA<UClass>()) && Frame.PutClassValue(Index, ReferenceClass, Cast<UClass>(Object.Get()));
    if (Kind == OrbitBlueprint::ReferenceKind)
        return OrbitBlueprint::PutReference(Frame, Index, ReferenceClass, Object.Get());
    if (OrbitBlueprint::UsesContainer(Kind))
        return Frame.PutContainerPayload(Index, Kind, Payload);
    if (Kind == OrbitBlueprint::ObjectType)
        return Frame.Put(Index, Object.Get());
    if (Kind == OrbitBlueprint::ActorType)
        return Frame.Put(Index, Actor.Get());
    if (Kind == OrbitBlueprint::ArrayType)
        return Frame.Put(Index, Array);
    if (Kind == OrbitBlueprint::MapType)
        return Frame.Put(Index, Map);
    if (Kind == OrbitBlueprint::SetType)
        return Frame.Put(Index, Set);
    if (Kind == OrbitBlueprint::IntType)
        return Frame.Put(Index, Integer);
    if (Kind == OrbitBlueprint::FloatType)
        return Frame.Put(Index, Number);
    if (Kind == OrbitBlueprint::BoolType)
        return Frame.Put(Index, Boolean);
    if (Kind == OrbitBlueprint::StringType)
        return Frame.Put(Index, String);
    if (Kind == OrbitBlueprint::NameType)
        return Frame.Put(Index, NameValue);
    if (Kind == OrbitBlueprint::TextType)
        return Frame.Put(Index, TextValue);
    if (Kind == OrbitBlueprint::VectorType)
        return Frame.Put(Index, Vector);
    return false;
}

bool FOrbitBlueprintValue::Get(const FOrbitCallFrame& Frame, int32 Index, FName Type, const FOrbitBlueprintEnum& Enum,
                               UScriptStruct* Expected)
{
    if (Expected)
    {
        const bool bArray = OrbitBlueprint::IsStructArray(Type);
        Kind = bArray ? OrbitBlueprint::StructArrayKind : OrbitBlueprint::StructKind;
        Structure = Expected;
        return Frame.GetPayload(Index, Expected, bArray, Payload);
    }
    Kind = Type;
    if (Enum.Type)
    {
        Kind = OrbitBlueprint::EnumType;
        return Enum.Get(Frame, Index, Byte);
    }
    if (Kind == OrbitBlueprint::ObjectType)
    {
        UObject* Value = nullptr;
        if (!Frame.Get(Index, Value))
            return false;
        Object = Value;
        return true;
    }
    if (Kind == OrbitBlueprint::ActorType)
    {
        AActor* Value = nullptr;
        if (!Frame.Get(Index, Value))
            return false;
        Actor = Value;
        return true;
    }
    if (Kind == OrbitBlueprint::ArrayType)
        return Frame.Get(Index, Array);
    if (Kind == OrbitBlueprint::MapType)
        return Frame.Get(Index, Map);
    if (Kind == OrbitBlueprint::SetType)
        return Frame.Get(Index, Set);
    if (Kind == OrbitBlueprint::IntType)
        return Frame.Get(Index, Integer);
    if (Kind == OrbitBlueprint::FloatType)
        return Frame.Get(Index, Number);
    if (Kind == OrbitBlueprint::BoolType)
        return Frame.Get(Index, Boolean);
    if (Kind == OrbitBlueprint::StringType)
        return Frame.Get(Index, String);
    if (Kind == OrbitBlueprint::NameType)
        return Frame.Get(Index, NameValue);
    if (Kind == OrbitBlueprint::TextType)
        return Frame.Get(Index, TextValue);
    if (Kind == OrbitBlueprint::VectorType)
        return Frame.Get(Index, Vector);
    return false;
}

const FOrbitBlueprintValue* FOrbitBlueprintPacket::Find(int32 Index, FName Kind) const
{
    if (static_cast<uint32>(Index) > OrbitBlueprint::ReturnIndex)
        return nullptr;
    const uint32 Bit = 1u << Index;
    if (!(OutputMask & Bit))
        return nullptr;
    const int32 Offset = FMath::CountBits(OutputMask & (Bit - 1));
    return Values.IsValidIndex(Offset) && Values[Offset].Kind == Kind ? &Values[Offset] : nullptr;
}

namespace OrbitBlueprint
{
// K2 specializes the wildcard pins. Read the actual property left by the VM, never the int32 placeholder.
struct FWildcardPin
{
    const FProperty* Property;
    UScriptStruct* Type;
    void* Address;
    bool bArray;

    explicit FWildcardPin(FFrame& Stack)
    {
        Stack.MostRecentProperty = nullptr;
        Stack.MostRecentPropertyAddress = nullptr;
        Stack.MostRecentPropertyContainer = nullptr;
        Stack.StepCompiledIn<FProperty>(nullptr);
        Address = Stack.MostRecentPropertyAddress;
        Property = Stack.MostRecentProperty;
        Type = StructType(Property);
        bArray = Stack.MostRecentProperty && Stack.MostRecentProperty->IsA<FArrayProperty>();
    }

    FOrbitBlueprintValue Pack() const
    {
        FOrbitBlueprintValue Input;
        if (const auto* Soft = CastField<FSoftObjectProperty>(Property))
        {
            if (Address)
            {
                const FOrbitSoftType Target = FOrbitSoftType::FromProperty(*Soft);
                Input.Kind = SoftPacketKind(Target);
                Input.ReferenceClass = Target.Base;
                Input.String = Soft->GetPropertyValue(Address).ToSoftObjectPath().ToString();
            }
            return Input;
        }
        if (const auto* Picker = CastField<FClassProperty>(Property))
        {
            if (Address)
            {
                Input.Kind = ClassReferenceKind;
                Input.ReferenceClass = Picker->MetaClass;
                Input.Object = Picker->GetObjectPropertyValue(Address);
            }
            return Input;
        }
        Input.ReferenceClass = ManagedReference(Property);
        if (Address && Property && Property->IsA<FNameProperty>())
        {
            Input.Kind = NameType;
            Input.NameValue = *static_cast<FName*>(Address);
            return Input;
        }
        if (Address && Property && Property->IsA<FTextProperty>())
        {
            Input.Kind = TextType;
            Input.TextValue = *static_cast<FText*>(Address);
            return Input;
        }
        if (const auto* Field = CastField<FObjectProperty>(Property))
        {
            if (Address && Input.ReferenceClass)
            {
                Input.Kind = ReferenceKind;
                Input.Object = Field->GetObjectPropertyValue(Address);
            }
            return Input;
        }
        if (FOrbitScriptBuffer::EncodeStruct(Type, bArray, Address, Input.Payload))
        {
            Input.Kind = bArray ? StructArrayKind : StructKind;
            Input.Structure = Type;
        }
        else if (!Type && FOrbitScriptBuffer::EncodeContainer(Property, Address, Input.Payload))
            Input.Kind = FOrbitScriptBuffer::ContainerType(Property);
        return Input;
    }

    void Apply(const FOrbitBlueprintPacket& Packet, int32 Index) const
    {
        if (const auto* Soft = CastField<FSoftObjectProperty>(Property))
        {
            const FOrbitSoftType Target = FOrbitSoftType::FromProperty(*Soft);
            const auto* Value = Packet.Find(Index, SoftPacketKind(Target));
            if (Value && Address && Value->ReferenceClass == Target.Base && Target.Accepts(Value->String))
                Soft->SetPropertyValue(Address, FSoftObjectPtr(FSoftObjectPath(Value->String)));
            return;
        }
        if (const auto* Picker = CastField<FClassProperty>(Property))
        {
            const auto* Value = Packet.Find(Index, ClassReferenceKind);
            if (Value && Address && Value->ReferenceClass == Picker->MetaClass)
            {
                UClass* Class = Cast<UClass>(Value->Object.Get());
                if (!Value->Object || (Class && Class->IsChildOf(Picker->MetaClass)))
                    Picker->SetObjectPropertyValue(Address, Class);
            }
            return;
        }
        if (Address && Property && Property->IsA<FNameProperty>())
        {
            if (const auto* Value = Packet.Find(Index, NameType))
                *static_cast<FName*>(Address) = Value->NameValue;
            return;
        }
        if (Address && Property && Property->IsA<FTextProperty>())
        {
            if (const auto* Value = Packet.Find(Index, TextType))
                *static_cast<FText*>(Address) = Value->TextValue;
            return;
        }
        if (const auto* Field = CastField<FObjectProperty>(Property))
        {
            const auto* Value = Packet.Find(Index, ReferenceKind);
            if (Value && Address && Value->ReferenceClass == Field->PropertyClass &&
                (!Value->Object || Value->Object->IsA(Field->PropertyClass)))
                Field->SetObjectPropertyValue(Address, Value->Object.Get());
            return;
        }
        if (!Type)
        {
            const FName Kind = FOrbitScriptBuffer::ContainerType(Property);
            if (const auto* Input = Packet.Find(Index, Kind);
                Input && Address && !Kind.IsNone() && ManagedReference(Property) == Input->ReferenceClass)
                FOrbitScriptBuffer::DecodeContainer(Property, Input->Payload, Address);
            return;
        }
        const auto* Value = Packet.Find(Index, bArray ? StructArrayKind : StructKind);
        if (Value && Address && Type && Value->Structure == Type)
            FOrbitScriptBuffer::DecodeStruct(Type, bArray, Value->Payload, Address);
    }
};
}

FOrbitBlueprintValue UOrbitBlueprintCalls::PackStruct(const int32& Value)
{
    checkNoEntry();
    return {};
}

void UOrbitBlueprintCalls::ReadStruct(const FOrbitBlueprintPacket& Packet, int32 Index, int32& Value)
{
    checkNoEntry();
}

void UOrbitBlueprintCalls::AssignStruct(int32& Target, const FOrbitBlueprintPacket& Packet, int32 Index)
{
    checkNoEntry();
}

DEFINE_FUNCTION(UOrbitBlueprintCalls::execPackStruct)
{
    const OrbitBlueprint::FWildcardPin Pin(Stack);
    P_FINISH;
    P_NATIVE_BEGIN;
    *static_cast<FOrbitBlueprintValue*>(RESULT_PARAM) = Pin.Pack();
    P_NATIVE_END;
}

DEFINE_FUNCTION(UOrbitBlueprintCalls::execReadStruct)
{
    P_GET_STRUCT_REF(FOrbitBlueprintPacket, Packet);
    P_GET_PROPERTY(FIntProperty, Index);
    const OrbitBlueprint::FWildcardPin Pin(Stack);
    P_FINISH;
    P_NATIVE_BEGIN;
    Pin.Apply(Packet, Index);
    P_NATIVE_END;
}

DEFINE_FUNCTION(UOrbitBlueprintCalls::execAssignStruct)
{
    const OrbitBlueprint::FWildcardPin Pin(Stack);
    P_GET_STRUCT_REF(FOrbitBlueprintPacket, Packet);
    P_GET_PROPERTY(FIntProperty, Index);
    P_FINISH;
    P_NATIVE_BEGIN;
    Pin.Apply(Packet, Index);
    P_NATIVE_END;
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

FOrbitBlueprintValue UOrbitBlueprintCalls::PackActor(AActor* Value)
{
    FOrbitBlueprintValue Input;
    Input.Kind = OrbitBlueprint::ActorType;
    Input.Actor = Value;
    return Input;
}

AActor* UOrbitBlueprintCalls::ReadActor(const FOrbitBlueprintPacket& Packet, int32 Index)
{
    const auto* Value = Packet.Find(Index, OrbitBlueprint::ActorType);
    return Value ? Value->Actor.Get() : nullptr;
}

void UOrbitBlueprintCalls::AssignActor(AActor*& Target, const FOrbitBlueprintPacket& Packet, int32 Index)
{
    if (const auto* Value = Packet.Find(Index, OrbitBlueprint::ActorType))
        Target = Value->Actor;
}

FOrbitBlueprintValue UOrbitBlueprintCalls::PackObject(UObject* Value)
{
    FOrbitBlueprintValue Input;
    Input.Kind = OrbitBlueprint::ObjectType;
    Input.Object = Value;
    return Input;
}

UObject* UOrbitBlueprintCalls::ReadObject(const FOrbitBlueprintPacket& Packet, int32 Index)
{
    const auto* Value = Packet.Find(Index, OrbitBlueprint::ObjectType);
    return Value ? Value->Object.Get() : nullptr;
}

void UOrbitBlueprintCalls::AssignObject(UObject*& Target, const FOrbitBlueprintPacket& Packet, int32 Index)
{
    if (const auto* Value = Packet.Find(Index, OrbitBlueprint::ObjectType))
        Target = Value->Object;
}

FOrbitBlueprintValue UOrbitBlueprintCalls::PackArray(const TArray<int32>& Value)
{
    FOrbitBlueprintValue Input;
    Input.Kind = OrbitBlueprint::ArrayType;
    Input.Array = Value;
    return Input;
}

TArray<int32> UOrbitBlueprintCalls::ReadArray(const FOrbitBlueprintPacket& Packet, int32 Index)
{
    const auto* Value = Packet.Find(Index, OrbitBlueprint::ArrayType);
    return Value ? Value->Array : TArray<int32>();
}

void UOrbitBlueprintCalls::AssignArray(TArray<int32>& Target, const FOrbitBlueprintPacket& Packet, int32 Index)
{
    if (const auto* Value = Packet.Find(Index, OrbitBlueprint::ArrayType))
        Target = Value->Array;
}

FOrbitBlueprintValue UOrbitBlueprintCalls::PackMap(const TMap<int32, int32>& Value)
{
    FOrbitBlueprintValue Input;
    Input.Kind = OrbitBlueprint::MapType;
    Input.Map = Value;
    return Input;
}

TMap<int32, int32> UOrbitBlueprintCalls::ReadMap(const FOrbitBlueprintPacket& Packet, int32 Index)
{
    const auto* Value = Packet.Find(Index, OrbitBlueprint::MapType);
    return Value ? Value->Map : TMap<int32, int32>();
}

void UOrbitBlueprintCalls::AssignMap(TMap<int32, int32>& Target, const FOrbitBlueprintPacket& Packet, int32 Index)
{
    if (const auto* Value = Packet.Find(Index, OrbitBlueprint::MapType))
        Target = Value->Map;
}

FOrbitBlueprintValue UOrbitBlueprintCalls::PackSet(const TSet<int32>& Value)
{
    FOrbitBlueprintValue Input;
    Input.Kind = OrbitBlueprint::SetType;
    Input.Set = Value;
    return Input;
}

TSet<int32> UOrbitBlueprintCalls::ReadSet(const FOrbitBlueprintPacket& Packet, int32 Index)
{
    const auto* Value = Packet.Find(Index, OrbitBlueprint::SetType);
    return Value ? Value->Set : TSet<int32>();
}

void UOrbitBlueprintCalls::AssignSet(TSet<int32>& Target, const FOrbitBlueprintPacket& Packet, int32 Index)
{
    if (const auto* Value = Packet.Find(Index, OrbitBlueprint::SetType))
        Target = Value->Set;
}

FOrbitBlueprintValue UOrbitBlueprintCalls::PackEnum(uint8 Value)
{
    FOrbitBlueprintValue Input;
    Input.Kind = OrbitBlueprint::EnumType;
    Input.Byte = Value;
    return Input;
}

uint8 UOrbitBlueprintCalls::ReadEnum(const FOrbitBlueprintPacket& Packet, int32 Index)
{
    const auto* Value = Packet.Find(Index, OrbitBlueprint::EnumType);
    return Value ? Value->Byte : 0;
}

void UOrbitBlueprintCalls::AssignEnum(uint8& Target, const FOrbitBlueprintPacket& Packet, int32 Index)
{
    if (const auto* Value = Packet.Find(Index, OrbitBlueprint::EnumType))
        Target = Value->Byte;
}
