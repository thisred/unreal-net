#include "OrbitActors.h"
#include "OrbitAsync.h"
#include "Engine/LatentActionManager.h"

#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "Engine/UserDefinedEnum.h"
#include "GameFramework/Actor.h"
#include "GameFramework/SaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "OrbitManagedObject.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "GameplayTagContainer.h"
#include "UObject/PrimaryAssetId.h"
#include "OrbitBlueprintInspection.h"
#include "OrbitCallFrame.h"
#include "UObject/EnumProperty.h"
#include "UObject/Package.h"
#include "UObject/ScriptInterface.h"
#include "UObject/StructOnScope.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/UserDefinedStruct.h"
#include "UObject/UnrealType.h"
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/EngineVersionComparison.h"
#endif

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

// Collection arguments are checked even when the actual collection is empty.
FString NativeShape(const FProperty* Field, bool bElement = false, bool bColorAlias = true, bool bLayout = false)
{
    if (!Field || Field->ArrayDim != 1 || Field->HasSetterOrGetter() || Field->HasAnyPropertyFlags(CPF_Deprecated | CPF_EditorOnly))
        return {};
    auto DescribeEnum = [bLayout](const UEnum* Enum)
    {
        FString Type = TEXT("enum:") + Enum->GetPathName();
        if (bLayout && Enum->IsA<UUserDefinedEnum>())
            Type += TEXT(":layout=") + ValueLayout(Enum);
        return Type;
    };
    if (const auto* Enum = CastField<FEnumProperty>(Field); Enum && Enum->GetEnum())
        return DescribeEnum(Enum->GetEnum());
    if (const auto* Byte = CastField<FByteProperty>(Field))
        return Byte->Enum ? DescribeEnum(Byte->Enum.Get()) : FString(TEXT("uint8"));
    if (Field->IsA<FDoubleProperty>()) return TEXT("double");
    if (Field->IsA<FInt64Property>()) return TEXT("int64");
    if (const auto* Soft = CastField<FSoftObjectProperty>(Field))
    {
        const FOrbitSoftType Reference = FOrbitSoftType::FromProperty(*Soft);
        if (!IsValid(Reference.Base)) return {};
        const TCHAR* Prefix = Reference.Kind == FOrbitSoftType::ClassKind ? TEXT("softclass:") : TEXT("softobject:");
        return Prefix + Reference.Base->GetPathName();
    }
    if (const auto* Picker = CastField<FClassProperty>(Field); Picker && Picker->MetaClass)
        return TEXT("class:") + Picker->MetaClass->GetPathName();
    if (const auto* Struct = CastField<FStructProperty>(Field); Struct && Struct->Struct)
    {
        const auto* Type = Struct->Struct.Get();
        if (Type == TBaseStructure<FVector>::Get()) return TEXT("FVector");
        if (Type == TBaseStructure<FVector2D>::Get()) return TEXT("FVector2D");
        if (Type == TBaseStructure<FVector4>::Get()) return TEXT("FVector4");
        if (Type == TBaseStructure<FQuat>::Get()) return TEXT("FQuat");
        if (Type == TBaseStructure<FRotator>::Get()) return TEXT("FRotator");
        if (Type == TBaseStructure<FTransform>::Get()) return TEXT("FTransform");
        if (Type == TBaseStructure<FLinearColor>::Get()) return TEXT("FLinearColor");
        if (bColorAlias && Type == TBaseStructure<FColor>::Get()) return TEXT("FColor");
        if (Type == FGameplayTag::StaticStruct()) return TEXT("FGameplayTag");
        if (Type == FGameplayTagContainer::StaticStruct()) return TEXT("FGameplayTagContainer");
        if (Type == FPrimaryAssetType::StaticStruct()) return TEXT("FPrimaryAssetType");
        if (Type == FPrimaryAssetId::StaticStruct()) return TEXT("FPrimaryAssetId");
        const FString Path = Type->GetPathName();
        if (Type == FInstancedStruct::StaticStruct()) return TEXT("FInstancedStruct");
        if ((!Path.StartsWith(TEXT("/Script/")) && !Path.StartsWith(TEXT("/Game/"))) ||
            Path == TEXT("/Script/Engine.LatentActionInfo")) return {};
        if (bLayout && Type->IsA<UUserDefinedStruct>())
            return TEXT("struct:") + Path + TEXT(":layout=") + ValueLayout(Type);
        return TEXT("struct:") + Path;
    }
    if (bElement)
    {
        if (const auto* Ref = CastField<FObjectProperty>(Field); Ref && Ref->PropertyClass && !Ref->IsA<FClassProperty>())
        {
            const auto* Class = Ref->PropertyClass.Get();
            if (Class == UObject::StaticClass()) return TEXT("UObject*");
            if (Class == AActor::StaticClass()) return TEXT("AActor*");
            if (Class->IsChildOf<AActor>()) return TEXT("actor:") + Class->GetPathName();
            if (Class->IsChildOf<UActorComponent>()) return TEXT("component:") + Class->GetPathName();
            return TEXT("object:") + Class->GetPathName();
        }
        if (Field->IsA<FIntProperty>()) return TEXT("int32");
        if (Field->IsA<FFloatProperty>()) return TEXT("float");
        if (Field->IsA<FBoolProperty>()) return TEXT("bool");
        if (Field->IsA<FStrProperty>()) return TEXT("FString");
        if (Field->IsA<FNameProperty>()) return TEXT("FName");
        if (Field->IsA<FTextProperty>()) return TEXT("FText");
        return {};
    }
    if (const auto* Array = CastField<FArrayProperty>(Field))
    {
        const FString Item = NativeShape(Array->Inner, true, bColorAlias, bLayout);
        if (!Item.IsEmpty()) return TEXT("array<") + Item + TEXT(">");
    }
    if (const auto* Set = CastField<FSetProperty>(Field))
    {
        const FString Item = NativeShape(Set->ElementProp, true, bColorAlias, bLayout);
        if (!Item.IsEmpty()) return TEXT("set<") + Item + TEXT(">");
    }
    if (const auto* Map = CastField<FMapProperty>(Field))
    {
        const FString Key = NativeShape(Map->KeyProp, true, bColorAlias, bLayout);
        const FString Item = NativeShape(Map->ValueProp, true, bColorAlias, bLayout);
        if (!Key.IsEmpty() && !Item.IsEmpty()) return TEXT("map<") + Key + TEXT(",") + Item + TEXT(">");
    }
    return {};
}

// The packet is ordinal, so names, enum meanings and nested target classes must
// match before any field is copied. Cooked FNames may have different casing.
// Use internal field names (including UDS GUIDs), never editor-only display names.
struct FValueLayout
{
    FString Text;
    TSet<const UObject*> Seen;
    TSet<FName>* Dependencies = nullptr;

    void Append(const FString& Part)
    {
        Text.AppendInt(Part.Len());
        Text += TEXT(":");
        Text += Part;
    }

    void VisitField(const FProperty* Field)
    {
        // NativeShape's element mode describes leaves only. Record each edge,
        // even when Visit has already seen the referenced struct or enum.
        if (const auto* Array = CastField<FArrayProperty>(Field))
        {
            Append(TEXT("ARRAY"));
            VisitField(Array->Inner);
            return;
        }
        if (const auto* Set = CastField<FSetProperty>(Field))
        {
            Append(TEXT("SET"));
            VisitField(Set->ElementProp);
            return;
        }
        if (const auto* Map = CastField<FMapProperty>(Field))
        {
            Append(TEXT("MAP"));
            Append(TEXT("KEY"));
            VisitField(Map->KeyProp);
            Append(TEXT("VALUE"));
            VisitField(Map->ValueProp);
            return;
        }
        // Keep the original spelling and byte order for non-container layouts.
        Append(NativeShape(Field, true).ToUpper());
        if (const auto* Struct = CastField<FStructProperty>(Field)) Visit(Struct->Struct.Get());
        else if (const auto* Enum = CastField<FEnumProperty>(Field)) Visit(Enum->GetEnum());
        else if (const auto* Byte = CastField<FByteProperty>(Field)) Visit(Byte->Enum.Get());
    }

    void Visit(const UObject* Type)
    {
        if (!Type || Seen.Contains(Type)) return;
        Seen.Add(Type);
        if (Dependencies) Dependencies->Add(Type->GetOutermost()->GetFName());
        Append(Type->GetPathName().ToUpper());
        if (const auto* Enum = Cast<UEnum>(Type))
        {
            const bool bUser = Enum->IsA<UUserDefinedEnum>();
            const int32 Count = Enum->NumEnums() - (bUser ? 1 : 0);
            Append(LexToString(Count));
            for (int32 Index = 0; Index < Count; ++Index)
            {
                Append(Enum->GetNameStringByIndex(Index).ToUpper());
                if (bUser) Append(Enum->GetAuthoredNameStringByIndex(Index));
                Append(LexToString(Enum->GetValueByIndex(Index)));
            }
        }
        else if (const auto* Struct = Cast<UScriptStruct>(Type))
        {
            TArray<const FProperty*> Fields;
            for (TFieldIterator<FProperty> It(Struct); It; ++It) Fields.Add(*It);
            Fields.Sort([](const FProperty& A, const FProperty& B) { return A.GetName().ToUpper() < B.GetName().ToUpper(); });
            Append(LexToString(Fields.Num()));
            for (const FProperty* Field : Fields)
            {
                Append(Field->GetName().ToUpper());
                VisitField(Field);
            }
        }
    }
};

FString ValueLayout(const UObject* Value, TSet<FName>* Dependencies)
{
    FValueLayout Layout;
    Layout.Dependencies = Dependencies;
    Layout.Visit(Value);
    return FGuid::NewDeterministicGuid(Layout.Text).ToString(EGuidFormats::Digits);
}

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
template<typename T>
static T* NewLayoutField(FField* Owner = nullptr, FName Name = TEXT("Items"))
{
#if UE_VERSION_OLDER_THAN(5, 8, 0)
    return new T(Owner, Name, RF_NoFlags);
#else
    return new T(Owner, Name);
#endif
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnrealNetContainerLayoutTest, "UnrealNet.Editor.ContainerLayouts",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FUnrealNetContainerLayoutTest::RunTest(const FString&)
{
    // Keep the internal field name unchanged, as when editing an existing UDS.
    const auto Describe = [](const auto& Field)
    {
        FValueLayout Layout;
        Layout.VisitField(Field.Get());
        return Layout.Text;
    };
    const TUniquePtr<FIntProperty> Scalar(NewLayoutField<FIntProperty>());
    TestEqual(TEXT("Legacy scalar encoding"), Describe(Scalar), FString(TEXT("5:INT32")));
    const TUniquePtr<FArrayProperty> Numbers(NewLayoutField<FArrayProperty>());
    Numbers->Inner = NewLayoutField<FIntProperty>(Numbers.Get(), TEXT("Item"));
    const TUniquePtr<FArrayProperty> Names(NewLayoutField<FArrayProperty>());
    Names->Inner = NewLayoutField<FNameProperty>(Names.Get(), TEXT("Item"));
    const TUniquePtr<FSetProperty> Unique(NewLayoutField<FSetProperty>());
    Unique->ElementProp = NewLayoutField<FIntProperty>(Unique.Get(), TEXT("Item"));
    TestNotEqual(TEXT("Element type"), Describe(Numbers), Describe(Names));
    TestNotEqual(TEXT("Array and set"), Describe(Numbers), Describe(Unique));

    const TUniquePtr<FMapProperty> Counts(NewLayoutField<FMapProperty>());
    Counts->KeyProp = NewLayoutField<FNameProperty>(Counts.Get(), TEXT("Key"));
    Counts->ValueProp = NewLayoutField<FIntProperty>(Counts.Get(), TEXT("Value"));
    const TUniquePtr<FMapProperty> Reversed(NewLayoutField<FMapProperty>());
    Reversed->KeyProp = NewLayoutField<FIntProperty>(Reversed.Get(), TEXT("Key"));
    Reversed->ValueProp = NewLayoutField<FNameProperty>(Reversed.Get(), TEXT("Value"));
    TestNotEqual(TEXT("Map key and value positions"), Describe(Counts), Describe(Reversed));
    const TUniquePtr<FMapProperty> Nested(NewLayoutField<FMapProperty>());
    Nested->KeyProp = NewLayoutField<FNameProperty>(Nested.Get(), TEXT("Key"));
    auto* Targets = NewLayoutField<FArrayProperty>(Nested.Get(), TEXT("Value"));
    Nested->ValueProp = Targets;
    auto* Target = NewLayoutField<FObjectProperty>(Targets, TEXT("Item"));
    Targets->Inner = Target;
    Target->PropertyClass = AActor::StaticClass();
    const FString Actors = Describe(Nested);
    Target->PropertyClass = UActorComponent::StaticClass();
    TestNotEqual(TEXT("Nested target class"), Describe(Nested), Actors);
    Target->PropertyClass = AActor::StaticClass();
    TestEqual(TEXT("Repeatable layout"), Describe(Nested), Actors);
    return true;
}
#endif

#if WITH_EDITOR
FString InspectType(const FProperty& Field, bool bNativeField)
{
    // A standalone class pin can use the dedicated class slot. A field inside a record always uses a packet.
    if (const auto* Picker = CastField<FClassProperty>(&Field); !bNativeField && Picker && Picker->MetaClass &&
        Field.ArrayDim == 1 && !Field.HasSetterOrGetter() && !Field.HasAnyPropertyFlags(CPF_Deprecated | CPF_EditorOnly))
    {
        const UClass* Base = Picker->MetaClass.Get();
        if (Base == AActor::StaticClass() || Base == UObject::StaticClass() ||
            Base == UActorComponent::StaticClass() || Base == USceneComponent::StaticClass())
            return FString::Printf(TEXT("TSubclassOf<%s%s>"), Base->GetPrefixCPP(), *Base->GetName());
    }
    FString Shape = NativeShape(&Field, true);
    if (Shape.IsEmpty()) Shape = NativeShape(&Field);
    return Shape;
}
#endif

bool HandlerFor(const FOrbitCallFrame& Frame, int32 Slot, const UFunction* Signature, FScriptDelegate& Handler)
{
    if (!Signature || !Frame.Get(Slot, Handler) || !Handler.IsBound()) return false;
    const auto* Receiver = Handler.GetUObject();
    const auto* Function = IsValid(Receiver) ? Receiver->FindFunction(Handler.GetFunctionName()) : nullptr;
    return Function && Signature->IsSignatureCompatibleWith(Function);
}

bool CopyDelegate(const FProperty& Field, void* Container, FOrbitCallFrame& Frame, int32 Slot, bool bWrite)
{
    const auto& Property = static_cast<const FDelegateProperty&>(Field);
    FScriptDelegate Handler;
    if (!bWrite)
    {
        Handler = Property.GetPropertyValue_InContainer(Container);
        if (Handler.IsBound())
        {
            auto* Function = Handler.GetUObject()->FindFunction(Handler.GetFunctionName());
            if (!Property.SignatureFunction || !Function || !Property.SignatureFunction->IsSignatureCompatibleWith(Function))
                return false;
        }
        return Frame.Put(Slot, Handler);
    }
    if (!HandlerFor(Frame, Slot, Property.SignatureFunction, Handler)) return false;
    Property.SetPropertyValue_InContainer(Container, Handler);
    return true;
}

int32 Subscribe(UObject* Target, const FProperty* Field, const FOrbitCallFrame& Frame, bool bBind)
{
    const auto* Signal = CastField<FMulticastDelegateProperty>(Field);
    if (!Signal || Signal->ArrayDim != 1 || Signal->HasSetterOrGetter() ||
        !Signal->HasAllPropertyFlags(CPF_BlueprintAssignable) ||
        Signal->HasAnyPropertyFlags(CPF_EditorOnly | CPF_Deprecated | CPF_BlueprintAuthorityOnly |
            CPF_NativeAccessSpecifierPrivate | CPF_NativeAccessSpecifierProtected)) return -4;
    FScriptDelegate Handler;
    if (!HandlerFor(Frame, 0, Signal->SignatureFunction, Handler)) return -4;
    void* Address = Signal->ContainerPtrToValuePtr<void>(Target);
    if (bBind)
    {
        // Do not claim an existing binding. Disposing our token must never remove someone else's listener.
        const auto* Existing = Signal->GetMulticastDelegate(Address);
        if (Existing && Existing->Contains(Handler)) return -4;
        Signal->AddDelegate(Handler, Target, Address);
    }
    else Signal->RemoveDelegate(Handler, Target, Address);
    return 0;
}

bool CopyInterface(const FProperty& Field, void* Container, FOrbitCallFrame& Frame, int32 Slot, bool bWrite)
{
    const auto& Property = static_cast<const FInterfaceProperty&>(Field);
    if (!bWrite) return Frame.PutInterface(Slot, Property.InterfaceClass, Property.GetPropertyValue_InContainer(Container));
    FScriptInterface Value;
    if (!Frame.GetInterface(Slot, Property.InterfaceClass, Value)) return false;
    Property.SetPropertyValue_InContainer(Container, Value);
    return true;
}

bool CopyClass(const FProperty& Field, void* Container, FOrbitCallFrame& Frame, int32 Slot, bool bWrite)
{
    const auto& Picker = static_cast<const FClassProperty&>(Field);
    if (!bWrite)
        return Frame.PutClassValue(Slot, Picker.MetaClass.Get(), Cast<UClass>(Picker.GetObjectPropertyValue_InContainer(Container)));
    UClass* Value = nullptr;
    if (!Frame.GetClassValue(Slot, Picker.MetaClass.Get(), Value)) return false;
    Picker.SetObjectPropertyValue_InContainer(Container, Value);
    return true;
}

bool CopyNative(const FProperty& Field, void* Container, FOrbitCallFrame& Frame, int32 Slot, bool bWrite)
{
    return Frame.TransferNativeValue(Slot, Field, Container, bWrite);
}

// Signature codes use ScriptValueKind. Fixed struct codes disambiguate the shared struct frame slot.
FCopy FindCodec(const FProperty* Field, uint8 Kind, FStringView Constraint)
{
    if (!Field || Field->ArrayDim != 1 || Field->HasAnyPropertyFlags(CPF_Deprecated | CPF_EditorOnly))
        return nullptr;
    if (Kind == 36)
        return Constraint.IsEmpty() && Field->IsA<FDelegateProperty>() && Field->HasAnyPropertyFlags(CPF_Parm)
            ? CopyDelegate : nullptr;
    if (Kind == 24)
    {
        const auto* Picker = CastField<FClassProperty>(Field);
        return Picker && Picker->MetaClass && !Picker->HasSetterOrGetter() &&
            Constraint.Equals(Picker->MetaClass->GetPathName(), OrbitNative::ReflectedNameCase) ? CopyClass : nullptr;
    }
    if (Kind == 28)
    {
        const auto* Pin = CastField<FInterfaceProperty>(Field);
        return Pin && Pin->InterfaceClass && Constraint.Equals(Pin->InterfaceClass->GetPathName(), OrbitNative::ReflectedNameCase)
            ? CopyInterface : nullptr;
    }
    if (Kind == 32)
    {
        // UHT also publishes Color under its reflected path. Both names use exactly the same packet.
        const bool bColorAlias = !Constraint.Contains(TEXT("struct:/Script/CoreUObject.Color"));
        const bool bLayout = Constraint.Contains(TEXT(":layout="));
        return !Constraint.IsEmpty() && Constraint.Equals(NativeShape(Field, false, bColorAlias, bLayout),
            OrbitNative::ReflectedNameCase) ? CopyNative : nullptr;
    }
    if (Kind >= 29 && Kind <= 31)
    {
        const auto* Object = CastField<FObjectProperty>(Field);
        if (!Object || Object->IsA<FClassProperty>() || Object->HasSetterOrGetter() || !Object->PropertyClass ||
            Constraint.IsEmpty() || !Constraint.Equals(Object->PropertyClass->GetPathName(), OrbitNative::ReflectedNameCase))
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
    case 38: return Struct && Struct->Struct == FGameplayTagContainer::StaticStruct() ? CopyValue<FGameplayTagContainer> : nullptr;
    case 39: return Struct && Struct->Struct == FPrimaryAssetType::StaticStruct() ? CopyValue<FPrimaryAssetType> : nullptr;
    case 40: return Struct && Struct->Struct == FPrimaryAssetId::StaticStruct() ? CopyValue<FPrimaryAssetId> : nullptr;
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

bool Callable(const UFunction* Function, bool bLibrary)
{
    if (!IsValid(Function) ||
        !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable) ||
        Function->HasAnyFunctionFlags(FUNC_Static) != bLibrary ||
        (bLibrary && !Function->HasAllFunctionFlags(FUNC_Native | FUNC_Public)) ||
        Function->HasAnyFunctionFlags(FUNC_Protected | FUNC_Private | FUNC_NetFuncFlags |
                                      FUNC_NetRequest | FUNC_NetResponse | FUNC_Delegate | FUNC_MulticastDelegate |
                                      FUNC_UbergraphFunction | FUNC_EditorOnly | FUNC_BlueprintAuthorityOnly))
        return false;
    const bool bFactory = bLibrary && Function->GetOwnerClass()->IsChildOf<UBlueprintAsyncActionBase>();
    if (bFactory)
    {
        const auto* Return = CastField<FObjectProperty>(Function->GetReturnProperty());
        if (!Return || Return->PropertyClass != Function->GetOwnerClass()) return false;
    }
#if WITH_METADATA
    if ((!bLibrary && (Function->HasMetaData(TEXT("Latent")) || Function->HasMetaData(TEXT("LatentInfo")))) ||
        Function->HasMetaData(TEXT("BlueprintProtected")) || (!bFactory && Function->HasMetaData(TEXT("BlueprintInternalUseOnly"))))
        return false;
#endif
    return true;
}

bool Signature(const UFunction* Function, const FString& Name, const uint8* Kinds, const FStringView* Types,
               int32 NumArgs, FParameter* Params, bool bLibrary)
{
    const bool bReturns = Kinds[NumArgs] != 0;
    if (!Callable(Function, bLibrary) || !Function->GetName().Equals(Name, OrbitNative::ReflectedNameCase) ||
        Function->NumParms != NumArgs + int32(bReturns))
        return false;
    // Iterate this implementation only. K2 can place a return pin before other output pins.
    int32 Index = 0;
    bool bFoundReturn = false;
    bool bFoundContext = false;
    bool bFoundLatent = false;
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
        if (Kind == 37)
        {
            const auto* Context = CastField<FObjectProperty>(Field);
            if (!bLibrary || bReturn || bFoundContext || !Context || Context->PropertyClass != UObject::StaticClass() ||
                Field->ArrayDim != 1 || !Types[Index].Equals(Field->GetName(), OrbitNative::ReflectedNameCase)) return false;
#if WITH_METADATA
            if (Function->GetMetaData(TEXT("WorldContext")) != Field->GetName()) return false;
#endif
            bFoundContext = true;
            Params[Index++] = {Field, nullptr};
            continue;
        }
        if (Kind == 41)
        {
            const auto* Info = CastField<FStructProperty>(Field);
            if (!bLibrary || bReturn || bReturns || bFoundLatent || !Info || Info->ArrayDim != 1 ||
                Info->Struct != FLatentActionInfo::StaticStruct() || !Types[Index].Equals(Field->GetName(), OrbitNative::ReflectedNameCase))
                return false;
#if WITH_METADATA
            if (Function->GetMetaData(TEXT("LatentInfo")) != Field->GetName()) return false;
#endif
            for (int32 Pin = 0; Pin < NumArgs; ++Pin)
                if ((Kinds[Pin] & (ByRef | Out)) || Kinds[Pin] == 36) return false;
            bFoundLatent = true;
            Params[Index++] = {Field, nullptr};
            continue;
        }
        const FCopy Copy = FindCodec(Field, Kind & 0x3f, Types[bReturn ? NumArgs : Index]);
        if (!Copy)
            return false;
        Params[bReturn ? ReturnSlot : Index++] = {Field, Copy};
    }
#if WITH_METADATA
    if (bLibrary && (Function->HasMetaData(TEXT("WorldContext")) != bFoundContext ||
        Function->HasMetaData(TEXT("Latent")) != bFoundLatent || Function->HasMetaData(TEXT("LatentInfo")) != bFoundLatent)) return false;
#endif
    return Index == NumArgs && bFoundReturn == bReturns;
}

int32 Call(UObject* Target, UClass* Base, const FString& Name, FName Id, const uint8* Kinds, const FStringView* Types, int32 NumArgs,
           FOrbitCallFrame& Frame, UWorld* World)
{
    UFunction* Declared = Base->FindFunctionByName(Id);
    UFunction* Actual = Target->FindFunction(Id);
    FParameter Params[ReturnSlot + 1];
    if (!Signature(Declared, Name, Kinds, Types, NumArgs, Params, World != nullptr) ||
        (Declared != Actual && (!IsValid(Actual) || !Actual->IsChildOf(Declared) ||
                                !Signature(Actual, Name, Kinds, Types, NumArgs, Params, World != nullptr))))
        return -4;

    FStructOnScope Arguments(Actual);
    uint8* Data = Arguments.GetStructMemory();
    for (int32 Index = 0; Index < NumArgs; ++Index)
    {
        const auto& Param = Params[Index];
        if (Kinds[Index] == 41)
        {
            UObject* Object = nullptr;
            if (!Frame.Get(Index, Object)) return -4;
            auto* Callback = Cast<UOrbitLatentCallback>(Object);
            if (!IsValid(Callback) || Callback->bDone || Callback->GetWorld() != World) return -4;
            *Param.Field->ContainerPtrToValuePtr<FLatentActionInfo>(Data) =
                FLatentActionInfo(0, 1, GET_FUNCTION_NAME_STRING_CHECKED(UOrbitLatentCallback, Resume), Callback);
            continue;
        }
        if (Kinds[Index] == 37)
        {
            static_cast<const FObjectProperty*>(Param.Field)->SetObjectPropertyValue_InContainer(Data, World);
            continue;
        }
        if (!(Kinds[Index] & Out) && !Param.Copy(*Param.Field, Data, Frame, Index, true))
            return -4;
    }
    const int32 Status = FOrbitScriptDispatch::CallProxy([&]()
    {
        Target->ProcessEvent(Actual, Data);
        return 0;
    }, &Frame);
    if (Status != 0) return Status;
    for (int32 Index = 0; Index < NumArgs; ++Index)
    {
        const auto& Param = Params[Index];
        if ((Kinds[Index] & (ByRef | Out)) && !Param.Copy(*Param.Field, Data, Frame, Index, false))
            return -4;
    }
    const auto& Result = Params[ReturnSlot];
    // GameplayStatics allocates a fresh save in the transient package. Give a managed
    // record a real world before issuing its first handle, preserving PIE isolation.
    if (World && Base == UGameplayStatics::StaticClass() && Id == GET_FUNCTION_NAME_CHECKED(UGameplayStatics, LoadGameFromSlot))
    {
        const auto* Value = CastField<FObjectProperty>(Result.Field);
        auto* Save = Value ? Cast<USaveGame>(Value->GetObjectPropertyValue_InContainer(Data)) : nullptr;
        if (IsValid(Save) && Cast<IOrbitObjectBinding>(Save) && Save->GetOuter() == GetTransientPackage() &&
            !Save->Rename(nullptr, World, REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional))
            return -4;
    }
    return !Result.Copy || Result.Copy(*Result.Field, Data, Frame, ReturnSlot, false) ? 0 : -4;
}
} // namespace BlueprintProxy

int32 CDECL BlueprintMember(uint64 Key, int32 TargetKind, const TCHAR* ClassPath, int32 PathLength,
                            int32 Op, const TCHAR* Name, int32 NameLength, const uint8* Kinds, int32 Count,
                            FOrbitCallFrame* Frame, const TCHAR* Constraints, int32 ConstraintLength)
{
    using namespace BlueprintProxy;
    int32 NullIndex;
    if (!IsInGameThread() || TargetKind < 1 || TargetKind > 4 || Op < 0 || Op > 7 ||
        !ClassPath || PathLength <= 0 || PathLength >= 2 * NAME_SIZE ||
        FStringView(ClassPath, PathLength).FindChar(0, NullIndex))
        return -2;
    const FString Path(PathLength, ClassPath);
    if (!Path.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) &&
        !Path.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
        return -4;
    UObject* Target = nullptr;
    UWorld* World = nullptr;
    UClass* Base = ResolveClassValue(Path);
    if (!Base || !IsClassValue(UObject::StaticClass(), Base)) return -4;
    if (TargetKind == 4)
    {
        if (Op != 3 || !Base->HasAnyClassFlags(CLASS_Native) ||
            (!Base->IsChildOf<UBlueprintFunctionLibrary>() && !Base->IsChildOf<UBlueprintAsyncActionBase>()))
            return -4;
        if (Key > MAX_uint32 || !(World = ResolveWorld(static_cast<uint32>(Key)))) return -1;
        Target = Base->GetDefaultObject();
        if (!IsValid(Target)) return -1;
    }
    else
    {
        Target = TargetKind == 1 ? static_cast<UObject*>(ResolveActor(Key)) :
                 TargetKind == 2 ? static_cast<UObject*>(ResolveActorComponent(Key)) : ResolveTrackedObject(Key);
        if (!IsValid(Target) || Target->IsTemplate() || Target->HasAnyFlags(RF_BeginDestroyed | RF_FinishDestroyed))
            return -1;
        if (!Target->IsA(Base) || Target->GetClass()->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists) ||
            TargetKind != (Base->IsChildOf<AActor>() ? 1 : Base->IsChildOf<UActorComponent>() ? 2 : 3))
            return -4;
    }
    if (Op == 0)
        return 0;
    if (Op == 7)
    {
        auto* Action = Cast<UBlueprintAsyncActionBase>(Target);
        if (!Action || !Base->IsChildOf<UBlueprintAsyncActionBase>() || Frame || Count || NameLength || ConstraintLength)
            return -4;
        Action->Activate();
        return 0;
    }
    if (!Frame || !Kinds || !Name || NameLength <= 0 || NameLength >= NAME_SIZE ||
        FStringView(Name, NameLength).FindChar(0, NullIndex) || Count < 1 || Count > ReturnSlot + 1 ||
        (Op != 3 && Op != 6 && Count != 1))
        return -2;
    if (Op == 6)
        return !ConstraintLength && FOrbitNativeParent::Call(Target, FStringView(Name, NameLength),
            MakeArrayView(Kinds, Count), *Frame) ? 0 : -4;
    const FName Id(NameLength, Name, FNAME_Find);
    if (Id.IsNone())
        return -4;
    const FString Exact(NameLength, Name);
    // Empty fields correspond to unconstrained pins. The last field describes the return.
    FStringView Types[ReturnSlot + 1];
    // A map can have two Blueprint values, each with a 32-digit layout suffix.
    if (ConstraintLength < 0 || ConstraintLength > Count * (2 * NAME_SIZE + 80)) return -2;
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
        return Call(Target, Base, Exact, Id, Kinds, Types, Count - 1, *Frame, World);

    const auto* Field = FindFProperty<FProperty>(Base, Id);
    if (Op == 4 || Op == 5)
    {
        if (Kinds[0] != 36 || ConstraintLength || !Field || !Field->GetName().Equals(Exact, OrbitNative::ReflectedNameCase) ||
            Field != FindFProperty<FProperty>(Target->GetClass(), Id)) return -4;
        return Subscribe(Target, Field, *Frame, Op == 4);
    }
    const bool bWrite = Op == 2;
    if (!Field || !Field->GetName().Equals(Exact, OrbitNative::ReflectedNameCase) || !Accessible(*Field, bWrite) ||
        Field != FindFProperty<FProperty>(Target->GetClass(), Id))
        return -4;
    const FCopy Copy = FindCodec(Field, Kinds[0], Types[0]);
    return Copy && Copy(*Field, Target, *Frame, 0, bWrite) ? 0 : -4;
}
} // namespace OrbitNative

bool FOrbitCallFrame::DispatchNativeEvent(UFunction* Function, void* Params, TConstArrayView<uint8> Kinds,
                                          TFunctionRef<int32(FOrbitCallFrame&)> Invoke)
{
    using namespace OrbitNative::BlueprintProxy;
    if (!IsInGameThread() || !IsValid(Function) || Kinds.IsEmpty() || Kinds.Num() > ReturnSlot + 1 ||
        !Function->HasAnyFunctionFlags(FUNC_BlueprintEvent) || Function->HasAnyFunctionFlags(FUNC_Static | FUNC_Native) ||
        !Function->GetOuterUClass()->HasAnyClassFlags(CLASS_Native))
        return false;
    const int32 Count = Kinds.Num() - 1;
    if (Function->NumParms != Count + (Kinds.Last() ? 1 : 0) || (!Params && Function->NumParms)) return false;
    FOrbitCallFrame Frame;
    FParameter Result;
    int32 Index = 0;
    for (TFieldIterator<FProperty> It(Function, EFieldIterationFlags::IncludeDeprecated); It; ++It)
    {
        const auto* Field = *It;
        if (!Field->HasAnyPropertyFlags(CPF_Parm)) continue;
        if (Field->HasAnyPropertyFlags(CPF_ReturnParm))
        {
            Result = {Field, FindCodec(Field, Kinds.Last(), {})};
            if (!Result.Copy) return false;
            continue;
        }
        if (Index == Count || (Field->HasAnyPropertyFlags(CPF_OutParm) && !Field->HasAnyPropertyFlags(CPF_ConstParm)))
            return false;
        const auto Copy = FindCodec(Field, Kinds[Index], {});
        if (!Copy || !Copy(*Field, Params, Frame, Index++, false)) return false;
    }
    if (Index != Count || Invoke(Frame) != 0) return false;
    return !Result.Copy || Result.Copy(*Result.Field, Params, Frame, ReturnSlot, true);
}
