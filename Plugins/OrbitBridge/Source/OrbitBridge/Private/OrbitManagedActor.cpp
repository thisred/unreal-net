#include "OrbitManagedActor.h"

#include "Components/SceneComponent.h"
#include "OrbitActors.h"
#include "OrbitCallFrame.h"
#include "OrbitScriptBuffer.h"
#include "OrbitScriptComponent.h"
#include "UObject/UnrealType.h"

static UOrbitScriptComponent* CreateOrbitScriptBridge(AActor& Owner, FName RootName = TEXT("OrbitRoot"))
{
    // Characters own a capsule and controllers own a transform. Never replace a native root.
    if (!Owner.GetRootComponent())
        Owner.SetRootComponent(Owner.CreateDefaultSubobject<USceneComponent>(RootName));
    // A registered native component gets BeginPlay before the owning Blueprint's ReceiveBeginPlay.
    auto* Bridge = Owner.CreateDefaultSubobject<UOrbitScriptComponent>(TEXT("OrbitActorBridge"));
    Bridge->bEditableWhenInherited = false;
    return Bridge;
}

AOrbitManagedActor::AOrbitManagedActor()
    : AOrbitManagedActor(TEXT("OrbitRoot"))
{
}

AOrbitManagedActor::AOrbitManagedActor(FName RootName)
{
    ScriptBridge = CreateOrbitScriptBridge(*this, RootName);
}

AOrbitManagedPawn::AOrbitManagedPawn()
{
    ScriptBridge = CreateOrbitScriptBridge(*this);
}

AOrbitManagedCharacter::AOrbitManagedCharacter()
{
    ScriptBridge = CreateOrbitScriptBridge(*this);
}

AOrbitManagedPlayerController::AOrbitManagedPlayerController()
{
    ScriptBridge = CreateOrbitScriptBridge(*this);
}

void IOrbitManagedOwner::SetScriptType(const TCHAR* ManagedType)
{
    if (auto* ScriptBridge = GetOrbitScriptBridge())
        ScriptBridge->ScriptType = ManagedType;
}

void IOrbitManagedOwner::SetScriptTickGroup(ETickingGroup Group)
{
    // The script's Tick callback runs on the bridge, independently of the owning actor's primary tick.
    if (auto* ScriptBridge = GetOrbitScriptBridge())
        ScriptBridge->PrimaryComponentTick.TickGroup = Group;
}

int32 IOrbitManagedOwner::CallScriptFunction(int32 Index, int32 Value)
{
    auto* ScriptBridge = GetOrbitScriptBridge();
    return IsValid(ScriptBridge) ? ScriptBridge->CallScriptFunction(Index, Value) : -1;
}

int32 IOrbitManagedOwner::CallScriptFrame(int32 Index, FOrbitCallFrame& Frame)
{
    auto* ScriptBridge = GetOrbitScriptBridge();
    return IsValid(ScriptBridge) ? ScriptBridge->CallScriptFrame(Index, Frame) : -1;
}

void IOrbitManagedOwner::PreserveScriptFailure(int32 Error)
{
    auto* ScriptBridge = GetOrbitScriptBridge();
    if (IsValid(ScriptBridge) && ScriptBridge->ScriptDispatch.ActiveFrame)
        ScriptBridge->ScriptDispatch.ActiveFrame->PreserveFailure(Error);
}

int32 IOrbitManagedOwner::ReadReference(const FOrbitComponentReference& Reference, uint64& Out) const
{
    const auto* ScriptBridge = GetOrbitScriptBridge();
    return IsValid(ScriptBridge) ? ScriptBridge->ReadReference(Reference, Out) : -1;
}

int32 IOrbitManagedOwner::ReadDefaultComponent(UActorComponent* Component, uint64& Out) const
{
    Out = 0;
    if (!IsValid(Component) || Cast<IOrbitManagedOwner>(Component->GetOwner()) != this)
        return -1;
    return OrbitNative::TrackActorComponent(Component, &Out);
}

int32 IOrbitManagedOwner::ReadScriptValue(int32 Slot, uint64& Out) const
{
    Out = 0;
    return -2;
}

int32 IOrbitManagedOwner::WriteScriptValue(int32 Slot, uint32 Bits)
{
    return -2;
}

int32 IOrbitManagedOwner::TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    return -2;
}

int32 IOrbitManagedOwner::InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out)
{
    return -2;
}

int32 IOrbitManagedOwner::InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame)
{
    return -2;
}

// A qualified Super call keeps pawn-specific damage checks and avoids reentering the generated override.
float AOrbitManagedActor::InvokeOrbitParentDamage(float Amount, const FDamageEvent& Event,
                                                  AController* InstigatorController, AActor* Causer)
{
    return Super::TakeDamage(Amount, Event, InstigatorController, Causer);
}

float AOrbitManagedPawn::InvokeOrbitParentDamage(float Amount, const FDamageEvent& Event,
                                                 AController* InstigatorController, AActor* Causer)
{
    return Super::TakeDamage(Amount, Event, InstigatorController, Causer);
}

float AOrbitManagedCharacter::InvokeOrbitParentDamage(float Amount, const FDamageEvent& Event,
                                                      AController* InstigatorController, AActor* Causer)
{
    return Super::TakeDamage(Amount, Event, InstigatorController, Causer);
}

float AOrbitManagedPlayerController::InvokeOrbitParentDamage(float Amount, const FDamageEvent& Event,
                                                             AController* InstigatorController, AActor* Causer)
{
    return Super::TakeDamage(Amount, Event, InstigatorController, Causer);
}

// FDamageEvent may be a derived point or radial event. Keep its actual reference on the synchronous UE stack.
struct IOrbitManagedOwner::FDamageCall
{
    const FDamageEvent& Event;
    AController* Controller;
    AActor* Causer;
    bool bCalled = false;
};

float IOrbitManagedOwner::DispatchManagedDamage(float Amount, const FDamageEvent& Event, AController* Controller,
                                                AActor* Causer)
{
    auto* ScriptBridge = GetOrbitScriptBridge();
    if (!IsInGameThread() || !IsValid(ScriptBridge) || !ScriptBridge->ActorKey)
        return InvokeOrbitParentDamage(Amount, Event, Controller, Causer);
    if (ActiveDamage || !FMath::IsFinite(Amount))
        return 0.f;
    FDamageCall Call{Event, Controller, Causer};
    TGuardValue<FDamageCall*> Guard(ActiveDamage, &Call);
    const int32 Bits = OrbitNative::DispatchScript(ScriptBridge->ActorKey, ScriptBridge->GetUniqueID(),
                                                   OrbitNative::EScriptOperation::TakeDamage, nullptr, Amount, 0);
    // The managed callback reserves negative NaN bit patterns for dispatch failures.
    float Result;
    FMemory::Memcpy(&Result, &Bits, sizeof(Result));
    return FMath::IsFinite(Result) ? Result : 0.f;
}

int32 IOrbitManagedOwner::CallParentDamage(uint32 ScriptId, float Amount, float& Out)
{
    const auto* ScriptBridge = GetOrbitScriptBridge();
    if (!ActiveDamage || ActiveDamage->bCalled || !FMath::IsFinite(Amount) || !IsValid(ScriptBridge) ||
        ScriptBridge->GetUniqueID() != ScriptId)
        return -1;
    ActiveDamage->bCalled = true;
    Out = InvokeOrbitParentDamage(Amount, ActiveDamage->Event, ActiveDamage->Controller, ActiveDamage->Causer);
    return 0;
}

int32 CDECL OrbitNative::CallParentDamage(uint64 ActorKey, uint32 ScriptId, float Amount, float* Out)
{
    auto* Actor = Cast<IOrbitManagedOwner>(ResolveActor(ActorKey));
    return Actor && Out ? Actor->CallParentDamage(ScriptId, Amount, *Out) : -1;
}

bool FOrbitBlueprintFunction::Matches(const UFunction* Function) const
{
    if (!Result.IsNone())
        return MatchesFrame(Function);
    const int32 Count = int32(!Argument.IsNone()) + int32(bReturnsInt);
    if (!Function || Function->GetFName() != Name || Function->NumParms != Count ||
        Function->ParmsSize != Count * sizeof(int32) || !Function->HasAnyFunctionFlags(FUNC_BlueprintCallable))
        return false;
    if (!Argument.IsNone())
    {
        const auto* Input = FindFProperty<FIntProperty>(Function, Argument);
        if (!Input || !Input->HasAnyPropertyFlags(CPF_Parm) ||
            Input->HasAnyPropertyFlags(CPF_OutParm | CPF_ReferenceParm))
            return false;
    }
    return bReturnsInt ? CastField<FIntProperty>(Function->GetReturnProperty()) != nullptr
                       : Function->GetReturnProperty() == nullptr;
}

void AOrbitBlueprintActor::ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,
                                           const TArray<FOrbitBlueprintFunction>& Functions,
                                           const TMap<FName, FOrbitBlueprintEnum>& Enums)
{
    if (GetClass()->GetSuperClass() == StaticClass())
    {
        ManagedClassName = Name;
        ManagedSchema = Schema;
        ManagedPropertySlots = Slots;
#if !WITH_EDITORONLY_DATA
        CookedProperties.Reset();
#endif
        ManagedPropertyEnums = Enums;
        ManagedFunctionSlots = Functions;
        SetScriptType(*Name);
    }
    else
    {
        SetScriptType(*GetManagedName());
    }
}

const AOrbitBlueprintActor* AOrbitBlueprintActor::FindScriptDefaults() const
{
    // Child Blueprints can still contain the old descriptor after the generated parent is recompiled.
    const UClass* Base = StaticClass();
    for (const UClass* Type = GetClass(); Type && Type != Base; Type = Type->GetSuperClass())
    {
        if (Type->GetSuperClass() != Base)
            continue;
        if (Type == GetClass() && HasAnyFlags(RF_ClassDefaultObject))
            return this;
        // Never force CDO construction while Kismet is reinstancing a class.
        const auto* Defaults = Cast<AOrbitBlueprintActor>(Type->GetDefaultObject(false));
        return IsValid(Defaults) ? Defaults : nullptr;
    }
    return nullptr;
}

const FString& AOrbitBlueprintActor::GetManagedName() const
{
    static const FString Empty;
    const auto* Defaults = FindScriptDefaults();
    return Defaults ? Defaults->ManagedClassName : Empty;
}

uint64 AOrbitBlueprintActor::GetManagedSchema() const
{
    const auto* Defaults = FindScriptDefaults();
    return Defaults ? Defaults->ManagedSchema : 0;
}

void AOrbitBlueprintActor::PostInitializeComponents()
{
    Super::PostInitializeComponents();
    SetScriptType(*GetManagedName());
}

int32 AOrbitBlueprintActor::DispatchManagedFunction(FName Method, int32 Argument)
{
    const auto* Defaults = FindScriptDefaults();
    if (!Defaults || !IsInGameThread())
        return -1;
    // A saved graph names a method. Alphabetical C# slot numbers can change when another method is added.
    const int32 Slot = Defaults->ManagedFunctionSlots.IndexOfByPredicate(
        [Method](const FOrbitBlueprintFunction& Entry)
        { return Entry.Name == Method && Entry.bDispatch && Entry.Result.IsNone(); });
    return Slot == INDEX_NONE ? -1 : CallScriptFunction(Slot, Argument);
}

int32 AOrbitBlueprintActor::InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out)
{
    Out = 0;
    const auto* Defaults = FindScriptDefaults();
    if (!Defaults || !Defaults->ManagedFunctionSlots.IsValidIndex(Slot) || !IsInGameThread())
        return -2;
    const auto& Entry = Defaults->ManagedFunctionSlots[Slot];
    if (Entry.bDelegate)
    {
        FOrbitCallFrame Frame;
        if (Entry.Parameters.Num() > 1 || (!Entry.Parameters.IsEmpty() && !Frame.Put(0, Argument)))
            return -2;
        return Broadcast(Entry, Frame);
    }
    UFunction* Target = FindFunction(Entry.Name);
    if (!Entry.bEvent || !Entry.Result.IsNone() || !Entry.Matches(Target))
        return -2;
    // Only the validated scalar ABI reaches this path. Look up the actual override after any reinstancing.
    int32 Parameters[2] = {};
    if (!Entry.Argument.IsNone())
        FindFProperty<FIntProperty>(Target, Entry.Argument)->SetPropertyValue_InContainer(Parameters, Argument);
    ProcessEvent(Target, Parameters);
    if (Entry.bReturnsInt)
        Out = CastFieldChecked<FIntProperty>(Target->GetReturnProperty())->GetPropertyValue_InContainer(Parameters);
    return 0;
}

const FProperty* AOrbitBlueprintActor::FindScriptProperty(int32 Slot) const
{
    const auto* Defaults = FindScriptDefaults();
    if (!Defaults || !Defaults->ManagedPropertySlots.IsValidIndex(Slot))
        return nullptr;
#if !WITH_EDITORONLY_DATA
    if (IsInGameThread())
    {
        auto& Properties = Defaults->CookedProperties;
        if (Properties.IsEmpty())
            Properties.SetNumZeroed(Defaults->ManagedPropertySlots.Num());
        auto& Field = Properties[Slot];
        if (!Field)
            Field = FindFProperty<FProperty>(Defaults->GetClass(), Defaults->ManagedPropertySlots[Slot],
                                             EFieldIterationFlags::None);
        return Field;
    }
#endif
    return FOrbitScriptBuffer::FindDeclaredProperty(Defaults->GetClass(), Defaults->ManagedPropertySlots[Slot]);
}

int32 AOrbitBlueprintActor::TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    if (!IsInGameThread())
        return -2;
    const FProperty* Field = FindScriptProperty(Slot);
    if (!Field || (bWrite && Field->HasAnyPropertyFlags(CPF_BlueprintReadOnly)))
        return -2;
    if (Kind == 15)
        return FOrbitScriptBuffer::TransferElement(Field, Field->ContainerPtrToValuePtr<void>(this), Data, Count,
                                                   bWrite);
    if (Kind == 16)
        return FOrbitScriptBuffer::TransferNestedElement(Field, Field->ContainerPtrToValuePtr<void>(this), Data, Count,
                                                         bWrite);
    if (Kind == 14)
        return FOrbitScriptBuffer::TransferContainer(Field, Field->ContainerPtrToValuePtr<void>(this), Kind, Data,
                                                     Count, bWrite);
    if (Field->IsA<FStrProperty>())
        return FOrbitScriptBuffer::Transfer(*Field->ContainerPtrToValuePtr<FString>(this), Kind, Data, Count, bWrite);
    if (const auto* Map = CastField<FMapProperty>(Field))
    {
        if (!Map->KeyProp->IsA<FIntProperty>() || !Map->ValueProp->IsA<FIntProperty>())
            return -2;
        return FOrbitScriptBuffer::Transfer(*Field->ContainerPtrToValuePtr<TMap<int32, int32>>(this), Kind, Data, Count,
                                            bWrite);
    }
    if (const auto* Set = CastField<FSetProperty>(Field))
    {
        if (!Set->ElementProp->IsA<FIntProperty>())
            return -2;
        return FOrbitScriptBuffer::Transfer(*Field->ContainerPtrToValuePtr<TSet<int32>>(this), Kind, Data, Count,
                                            bWrite);
    }
    if (const auto* Array = CastField<FArrayProperty>(Field))
    {
        if (const auto* Inner = CastField<FStructProperty>(Array->Inner))
            return FOrbitScriptBuffer::TransferStructArray(Inner->Struct, Array->ContainerPtrToValuePtr<void>(this),
                                                           Kind, Data, Count, bWrite);
        if (!Array->Inner->IsA<FIntProperty>())
            return -2;
        return FOrbitScriptBuffer::Transfer(*Field->ContainerPtrToValuePtr<TArray<int32>>(this), Kind, Data, Count,
                                            bWrite);
    }
    if (const auto* Struct = CastField<FStructProperty>(Field))
    {
        if (Struct->Struct == TBaseStructure<FVector>::Get())
            return FOrbitScriptBuffer::Transfer(*Field->ContainerPtrToValuePtr<FVector>(this), Kind, Data, Count,
                                                bWrite);
        return FOrbitScriptBuffer::TransferStruct(Struct->Struct, Field->ContainerPtrToValuePtr<void>(this), Kind, Data,
                                                  Count, bWrite);
    }
    if (const auto* Object = CastField<FObjectProperty>(Field))
    {
        UObject* Current = Object->GetObjectPropertyValue_InContainer(this);
        if (Object->PropertyClass == AActor::StaticClass())
        {
            TObjectPtr<AActor> Actor = Cast<AActor>(Current);
            const int32 Result = FOrbitScriptBuffer::Transfer(Actor, Kind, Data, Count, bWrite);
            if (!Result && bWrite)
                Object->SetObjectPropertyValue_InContainer(this, Actor.Get());
            return Result;
        }
        if (Object->PropertyClass != UObject::StaticClass())
            return -2;
        TObjectPtr<UObject> Value = Current;
        const int32 Result = FOrbitScriptBuffer::Transfer(Value, Kind, Data, Count, bWrite);
        if (!Result && bWrite)
            Object->SetObjectPropertyValue_InContainer(this, Value.Get());
        return Result;
    }
    const auto* Byte = CastField<FByteProperty>(Field);
    if (!Byte || Kind != 5 || Count < 0 || Count > 65536 || (Count && !Data) || (bWrite && Count != 1))
        return -2;
    const auto* Defaults = FindScriptDefaults();
    const auto* Enum = Defaults ? Defaults->ManagedPropertyEnums.Find(Field->GetFName()) : nullptr;
    if (!Enum || !Enum->Type || Byte->Enum != Enum->Type)
        return -2;
    if (bWrite)
    {
        const int32 Ordinal = Enum->Values.IndexOfByKey(*static_cast<uint8*>(Data));
        if (Ordinal == INDEX_NONE)
            return -4;
        Byte->SetPropertyValue_InContainer(this, static_cast<uint8>(Ordinal));
        return 0;
    }
    const uint8 Ordinal = Byte->GetPropertyValue_InContainer(this);
    if (!Enum->Values.IsValidIndex(Ordinal))
        return -4;
    if (Count)
        *static_cast<uint8*>(Data) = Enum->Values[Ordinal];
    return 1;
}

int32 AOrbitBlueprintActor::ReadScriptValue(int32 Slot, uint64& Out) const
{
    Out = 0;
    if (Slot == -1)
    {
        Out = GetManagedSchema();
        return Out ? 0 : -2;
    }
    const FProperty* Property = FindScriptProperty(Slot);
    if (const auto* Int = CastField<FIntProperty>(Property))
        Out = static_cast<uint32>(Int->GetPropertyValue_InContainer(this));
    else if (const auto* Bool = CastField<FBoolProperty>(Property))
        Out = Bool->GetPropertyValue_InContainer(this) ? 1u : 0u;
    else if (const auto* Float = CastField<FFloatProperty>(Property))
    {
        const float Value = Float->GetPropertyValue_InContainer(this);
        uint32 Bits;
        FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
        Out = Bits;
    }
    else
        return -2;
    return 0;
}

int32 AOrbitBlueprintActor::WriteScriptValue(int32 Slot, uint32 Bits)
{
    const FProperty* Property = FindScriptProperty(Slot);
    if (!Property || Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly))
        return -2;
    if (const auto* Int = CastField<FIntProperty>(Property))
        Int->SetPropertyValue_InContainer(this, static_cast<int32>(Bits));
    else if (const auto* Bool = CastField<FBoolProperty>(Property))
        Bool->SetPropertyValue_InContainer(this, Bits != 0);
    else if (const auto* Float = CastField<FFloatProperty>(Property))
    {
        float Value;
        FMemory::Memcpy(&Value, &Bits, sizeof(Value));
        Float->SetPropertyValue_InContainer(this, Value);
    }
    else
        return -2;
    return 0;
}
