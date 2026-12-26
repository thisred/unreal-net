#include "OrbitManagedActor.h"

#include "Components/SceneComponent.h"
#include "OrbitActors.h"
#include "OrbitBlueprintBinding.h"
#include "OrbitBridge.h"
#include "OrbitCallFrame.h"
#include "OrbitScenePreview.h"
#include "OrbitScriptBuffer.h"
#include "OrbitScriptComponent.h"
#include "UObject/UnrealType.h"

UOrbitScriptComponent* IOrbitManagedOwner::CreateOrbitScriptBridge(AActor& Owner, FName RootName)
{
    // Some UE bases already own the root. NAME_None leaves the native layout intact.
    if (!RootName.IsNone() && !Owner.GetRootComponent())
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

AOrbitBlueprintCameraActor::AOrbitBlueprintCameraActor()
{
    ScriptBridge = CreateOrbitScriptBridge(*this, NAME_None);
}

float AOrbitBlueprintCameraActor::InvokeOrbitParentDamage(float Amount, const FDamageEvent& Event,
    AController* Controller, AActor* Causer)
{
    return Super::TakeDamage(Amount, Event, Controller, Causer);
}

AOrbitBlueprintStaticMeshActor::AOrbitBlueprintStaticMeshActor()
{
    ScriptBridge = CreateOrbitScriptBridge(*this, NAME_None);
}

float AOrbitBlueprintStaticMeshActor::InvokeOrbitParentDamage(float Amount, const FDamageEvent& Event,
    AController* Controller, AActor* Causer)
{
    return Super::TakeDamage(Amount, Event, Controller, Causer);
}

AOrbitManagedPawn::AOrbitManagedPawn()
    : AOrbitManagedPawn(TEXT("OrbitRoot"))
{
}

AOrbitManagedPawn::AOrbitManagedPawn(FName RootName)
{
    ScriptBridge = CreateOrbitScriptBridge(*this, RootName);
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

bool IOrbitManagedOwner::SetNetworkObject(UObject* Object, bool bRegister)
{
    auto* Bridge = GetOrbitScriptBridge();
    auto* Actor = IsValid(Bridge) ? Bridge->GetOwner() : nullptr;
    if (!IsValid(Actor) || !IsValid(Object) || Object->GetOuter() != Actor ||
        !Actor->HasAuthority() || !Actor->IsUsingRegisteredSubObjectList())
        return false;
    if (!bRegister)
    {
        if (!Bridge->NetworkObjects.Contains(Object))
            return false;
        if (Actor->IsReplicatedSubObjectRegistered(Object))
            Actor->RemoveReplicatedSubObject(Object);
        Bridge->NetworkObjects.RemoveSingleSwap(Object);
        return true;
    }
    if (Bridge->IsBeingDestroyed() || Actor->IsActorBeingDestroyed() || !Actor->GetIsReplicated() ||
        !Object->IsSupportedForNetworking() || Actor->IsReplicatedSubObjectRegistered(Object))
        return false;
    Actor->AddReplicatedSubObject(Object);
    if (!Actor->IsReplicatedSubObjectRegistered(Object))
        return false;
    Bridge->NetworkObjects.Add(Object);
    return true;
}

void IOrbitManagedOwner::NotifyScriptReplication(int32 Index)
{
    NotifyScriptReplication(Index, [this, Index]() { CallScriptFunction(Index, 0); });
}

void IOrbitManagedOwner::NotifyScriptReplication(int32 Index, TFunction<void()> Callback)
{
    if (auto* Bridge = GetOrbitScriptBridge(); IsValid(Bridge))
        Bridge->NotifyScriptReplication(Index, MoveTemp(Callback));
}

int32 IOrbitManagedOwner::CallScriptFunction(int32 Index, int32 Value)
{
    auto* ScriptBridge = GetOrbitScriptBridge();
    if (IsValid(ScriptBridge)) return ScriptBridge->CallScriptFunction(Index, Value);
    FOrbitCallFrame::Reject(Cast<UObject>(this), TEXT("scalar"), TEXT("bridge lookup"));
    return 0;
}

int32 IOrbitManagedOwner::CallScriptFrame(int32 Index, FOrbitCallFrame& Frame)
{
    auto* ScriptBridge = GetOrbitScriptBridge();
    if (IsValid(ScriptBridge)) return ScriptBridge->CallScriptFrame(Index, Frame);
    FOrbitCallFrame::Reject(Cast<UObject>(this), TEXT("frame"), TEXT("bridge lookup"));
    return -1;
}

void IOrbitManagedOwner::PreserveScriptFailure(int32 Error)
{
    auto* ScriptBridge = GetOrbitScriptBridge();
    if (IsValid(ScriptBridge))
        ScriptBridge->PreserveScriptFailure(Error);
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

AOrbitBlueprintActor::AOrbitBlueprintActor() = default;

AOrbitBlueprintActor::AOrbitBlueprintActor(FName RootName)
    : Super(RootName)
{
}

AOrbitBlueprintRootActor::AOrbitBlueprintRootActor()
    : Super(NAME_None)
{
}

// Each native parent owns its reflected K2 functions. Keep their forwarding and initialization identical.
#define ORBIT_IMPLEMENT_BLUEPRINT_ACTOR(Host)                                                                  \
    void Host::ConfigureScript(const FString& Name, uint64 Schema, const TArray<FName>& Slots,                 \
                               const TArray<FOrbitBlueprintFunction>& Functions,                               \
                               const TMap<FName, FOrbitBlueprintEnum>& Enums, UClass* DeclaringClass,          \
                               int32 DefaultComponentCount, bool bDispatchDamage)                              \
    {                                                                                                          \
        bOrbitManagedDamage = bDispatchDamage;                                                                 \
        SetScriptType(*FOrbitBlueprintBinding::Configure(this, Name, Schema, Slots, Functions, Enums,          \
                                                        DeclaringClass, DefaultComponentCount));               \
    }                                                                                                          \
    float Host::TakeDamage(float Amount, const FDamageEvent& Event, AController* Source, AActor* Causer)       \
    {                                                                                                          \
        return bOrbitManagedDamage ? DispatchManagedDamage(Amount, Event, Source, Causer)                       \
                                   : Super::TakeDamage(Amount, Event, Source, Causer);                        \
    }                                                                                                          \
    const FString& Host::GetManagedName() const { return FOrbitBlueprintBinding::GetManagedName(this); }       \
    uint64 Host::GetManagedSchema() const { return FOrbitBlueprintBinding::GetManagedSchema(this); }           \
    void Host::PostInitializeComponents()                                                                      \
    {                                                                                                          \
        Super::PostInitializeComponents();                                                                     \
        SetScriptType(*GetManagedName());                                                                      \
    }                                                                                                          \
    int32 Host::DispatchManagedFunction(FName Method, int32 Argument)                                          \
    {                                                                                                          \
        return FOrbitBlueprintBinding::DispatchFunction(this, Method, Argument);                               \
    }                                                                                                          \
    FOrbitBlueprintPacket Host::DispatchManagedFrame(FName Method, const TArray<FOrbitBlueprintValue>& Inputs) \
    {                                                                                                          \
        return FOrbitBlueprintBinding::DispatchFrame(this, Method, Inputs);                                    \
    }                                                                                                          \
    int32 Host::InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out)                                      \
    {                                                                                                          \
        return FOrbitBlueprintBinding::InvokeEvent(this, Slot, Argument, Out);                                 \
    }                                                                                                          \
    int32 Host::InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame)                                          \
    {                                                                                                          \
        return FOrbitBlueprintBinding::InvokeFrame(this, Slot, Frame);                                         \
    }                                                                                                          \
    int32 Host::ReadScriptValue(int32 Slot, uint64& Out) const                                                 \
    {                                                                                                          \
        return FOrbitBlueprintBinding::Read(this, Slot, Out);                                                  \
    }                                                                                                          \
    int32 Host::WriteScriptValue(int32 Slot, uint32 Bits)                                                      \
    {                                                                                                          \
        return FOrbitBlueprintBinding::Write(this, Slot, Bits);                                                \
    }                                                                                                          \
    int32 Host::TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite)              \
    {                                                                                                          \
        return FOrbitBlueprintBinding::Transfer(this, Slot, Kind, Data, Count, bWrite);                        \
    }

ORBIT_IMPLEMENT_BLUEPRINT_ACTOR(AOrbitBlueprintActor)
ORBIT_IMPLEMENT_BLUEPRINT_ACTOR(AOrbitBlueprintCameraActor)
ORBIT_IMPLEMENT_BLUEPRINT_ACTOR(AOrbitBlueprintStaticMeshActor)
ORBIT_IMPLEMENT_BLUEPRINT_ACTOR(AOrbitBlueprintPawn)
ORBIT_IMPLEMENT_BLUEPRINT_ACTOR(AOrbitBlueprintCharacter)
ORBIT_IMPLEMENT_BLUEPRINT_ACTOR(AOrbitBlueprintPlayerController)
#undef ORBIT_IMPLEMENT_BLUEPRINT_ACTOR

#if WITH_EDITOR
// Resolve from the active editor layout, so no preview metadata or callbacks are cooked.
#define ORBIT_IMPLEMENT_BLUEPRINT_PREVIEW(Host)                                     \
    void Host::OnConstruction(const FTransform& Transform)                          \
    {                                                                              \
        Super::OnConstruction(Transform);                                            \
        FOrbitBridge::EditorActorPreview().ExecuteIfBound(this, GetManagedName());   \
    }                                                                              \
    void Host::BeginPlay()                                                          \
    {                                                                              \
        UOrbitScenePreview::ClearScenePreview(this);                                \
        Super::BeginPlay();                                                        \
    }

ORBIT_IMPLEMENT_BLUEPRINT_PREVIEW(AOrbitBlueprintActor)
ORBIT_IMPLEMENT_BLUEPRINT_PREVIEW(AOrbitBlueprintCameraActor)
ORBIT_IMPLEMENT_BLUEPRINT_PREVIEW(AOrbitBlueprintStaticMeshActor)
ORBIT_IMPLEMENT_BLUEPRINT_PREVIEW(AOrbitBlueprintPawn)
ORBIT_IMPLEMENT_BLUEPRINT_PREVIEW(AOrbitBlueprintCharacter)
ORBIT_IMPLEMENT_BLUEPRINT_PREVIEW(AOrbitBlueprintPlayerController)
#undef ORBIT_IMPLEMENT_BLUEPRINT_PREVIEW
#endif

int32 FOrbitBlueprintBinding::InvokeBlueprintEvent(UObject* Instance, const FOrbitBlueprintFunction& Entry,
                                                   int32 Argument, int32& Out)
{
    if (Entry.bDelegate)
    {
        FOrbitCallFrame Frame;
        if (Entry.Parameters.Num() > 1 || (!Entry.Parameters.IsEmpty() && !Frame.Put(0, Argument)))
            return -2;
        return Broadcast(Instance, Entry, Frame);
    }
    UFunction* Target = Instance->FindFunction(Entry.Name);
    if (!Entry.bEvent || !Entry.Result.IsNone() || !Entry.Matches(Target))
        return -2;
    // Only the validated scalar ABI reaches this path. Look up the actual override after any reinstancing.
    int32 Parameters[2] = {};
    if (!Entry.Argument.IsNone())
        FindFProperty<FIntProperty>(Target, Entry.Argument)->SetPropertyValue_InContainer(Parameters, Argument);
    Instance->ProcessEvent(Target, Parameters);
    if (Entry.bReturnsInt)
        Out = CastFieldChecked<FIntProperty>(Target->GetReturnProperty())->GetPropertyValue_InContainer(Parameters);
    return 0;
}

int32 FOrbitBlueprintBinding::TransferProperty(UObject* Instance, const FProperty* Field,
                                               const TMap<FName, FOrbitBlueprintEnum>& Enums, int32 Kind, void* Data,
                                               int32 Count, bool bWrite)
{
    if (Kind == 15)
        return FOrbitScriptBuffer::TransferElement(Field, Field->ContainerPtrToValuePtr<void>(Instance), Data, Count,
                                                   bWrite);
    if (Kind == 16)
        return FOrbitScriptBuffer::TransferNestedElement(Field, Field->ContainerPtrToValuePtr<void>(Instance), Data, Count,
                                                         bWrite);
    if (Kind == 14)
        return FOrbitScriptBuffer::TransferContainer(Field, Field->ContainerPtrToValuePtr<void>(Instance), Kind, Data,
                                                     Count, bWrite);
    if (Field->IsA<FStrProperty>())
        return FOrbitScriptBuffer::Transfer(*Field->ContainerPtrToValuePtr<FString>(Instance), Kind, Data, Count, bWrite);
    if (Field->IsA<FNameProperty>())
        return FOrbitScriptBuffer::Transfer(*Field->ContainerPtrToValuePtr<FName>(Instance), Kind, Data, Count, bWrite);
    if (Field->IsA<FTextProperty>())
        return FOrbitScriptBuffer::Transfer(*Field->ContainerPtrToValuePtr<FText>(Instance), Kind, Data, Count, bWrite);
    if (const auto* Soft = CastField<FSoftObjectProperty>(Field))
    {
        FString Path = bWrite ? FString() : Soft->GetPropertyValue_InContainer(Instance).ToSoftObjectPath().ToString();
        const int32 Result = FOrbitSoftType::FromProperty(*Soft).Transfer(Path, Kind, Data, Count, bWrite);
        if (bWrite && Result == 0)
            Soft->SetPropertyValue_InContainer(Instance, FSoftObjectPtr(FSoftObjectPath(Path)));
        return Result;
    }
    if (const auto* Picker = CastField<FClassProperty>(Field))
    {
        UClass* Value = Cast<UClass>(Picker->GetObjectPropertyValue_InContainer(Instance));
        const int32 Result = FOrbitScriptBuffer::TransferClass(Picker->MetaClass.Get(), Value, Kind, Data, Count, bWrite);
        if (bWrite && Result == 0)
        {
            if (!IsValid(Instance))
                return -1;
            Picker->SetObjectPropertyValue_InContainer(Instance, Value);
        }
        return Result;
    }
    if (const auto* Map = CastField<FMapProperty>(Field))
    {
        if (!Map->KeyProp->IsA<FIntProperty>() || !Map->ValueProp->IsA<FIntProperty>())
            return -2;
        return FOrbitScriptBuffer::Transfer(*Field->ContainerPtrToValuePtr<TMap<int32, int32>>(Instance), Kind, Data, Count,
                                            bWrite);
    }
    if (const auto* Set = CastField<FSetProperty>(Field))
    {
        if (!Set->ElementProp->IsA<FIntProperty>())
            return -2;
        return FOrbitScriptBuffer::Transfer(*Field->ContainerPtrToValuePtr<TSet<int32>>(Instance), Kind, Data, Count,
                                            bWrite);
    }
    if (const auto* Array = CastField<FArrayProperty>(Field))
    {
        if (const auto* Inner = CastField<FStructProperty>(Array->Inner))
            return FOrbitScriptBuffer::TransferStructArray(Inner->Struct, Array->ContainerPtrToValuePtr<void>(Instance),
                                                           Kind, Data, Count, bWrite);
        if (!Array->Inner->IsA<FIntProperty>())
            return -2;
        return FOrbitScriptBuffer::Transfer(*Field->ContainerPtrToValuePtr<TArray<int32>>(Instance), Kind, Data, Count,
                                            bWrite);
    }
    if (const auto* Struct = CastField<FStructProperty>(Field))
    {
        if (Struct->Struct == TBaseStructure<FVector>::Get())
            return FOrbitScriptBuffer::Transfer(*Field->ContainerPtrToValuePtr<FVector>(Instance), Kind, Data, Count,
                                                bWrite);
        return FOrbitScriptBuffer::TransferStruct(Struct->Struct, Field->ContainerPtrToValuePtr<void>(Instance), Kind, Data,
                                                  Count, bWrite);
    }
    if (Field->IsA<FWeakObjectProperty>())
        return FOrbitScriptBuffer::TransferWeak(Field, Field->ContainerPtrToValuePtr<void>(Instance), Kind, Data, Count,
                                                 bWrite);
    if (const auto* Object = CastField<FObjectProperty>(Field))
    {
        UObject* Current = Object->GetObjectPropertyValue_InContainer(Instance);
        if (Object->PropertyClass == AActor::StaticClass())
        {
            TObjectPtr<AActor> Actor = Cast<AActor>(Current);
            const int32 Result = FOrbitScriptBuffer::Transfer(Actor, Kind, Data, Count, bWrite);
            if (!Result && bWrite)
                Object->SetObjectPropertyValue_InContainer(Instance, Actor.Get());
            return Result;
        }
        if (Object->PropertyClass != UObject::StaticClass())
            return FOrbitScriptBuffer::TransferTypedObject(Field, Field->ContainerPtrToValuePtr<void>(Instance),
                                                            Kind, Data, Count, bWrite);
        TObjectPtr<UObject> Value = Current;
        const int32 Result = FOrbitScriptBuffer::Transfer(Value, Kind, Data, Count, bWrite);
        if (!Result && bWrite)
            Object->SetObjectPropertyValue_InContainer(Instance, Value.Get());
        return Result;
    }
    const auto* Byte = CastField<FByteProperty>(Field);
    if (!Byte || Kind != 5 || Count < 0 || Count > 65536 || (Count && !Data) || (bWrite && Count != 1))
        return -2;
    const auto* Enum = Enums.Find(Field->GetFName());
    if (!Enum || !Enum->Type || Byte->Enum != Enum->Type)
        return -2;
    if (bWrite)
    {
        const int32 Ordinal = Enum->Values.IndexOfByKey(*static_cast<uint8*>(Data));
        if (Ordinal == INDEX_NONE)
            return -4;
        Byte->SetPropertyValue_InContainer(Instance, static_cast<uint8>(Ordinal));
        return 0;
    }
    const uint8 Ordinal = Byte->GetPropertyValue_InContainer(Instance);
    if (!Enum->Values.IsValidIndex(Ordinal))
        return -4;
    if (Count)
        *static_cast<uint8*>(Data) = Enum->Values[Ordinal];
    return 1;
}

int32 FOrbitBlueprintBinding::ReadProperty(const UObject* Instance, const FProperty* Property, uint64& Out)
{
    if (const auto* Int = CastField<FIntProperty>(Property))
        Out = static_cast<uint32>(Int->GetPropertyValue_InContainer(Instance));
    else if (const auto* Bool = CastField<FBoolProperty>(Property))
        Out = Bool->GetPropertyValue_InContainer(Instance) ? 1u : 0u;
    else if (const auto* Float = CastField<FFloatProperty>(Property))
    {
        const float Value = Float->GetPropertyValue_InContainer(Instance);
        uint32 Bits;
        FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
        Out = Bits;
    }
    else
        return -2;
    return 0;
}

int32 FOrbitBlueprintBinding::WriteProperty(UObject* Instance, const FProperty* Property, uint32 Bits)
{
    if (!Property || !CanWrite(Property))
        return -2;
    if (const auto* Int = CastField<FIntProperty>(Property))
        Int->SetPropertyValue_InContainer(Instance, static_cast<int32>(Bits));
    else if (const auto* Bool = CastField<FBoolProperty>(Property))
        Bool->SetPropertyValue_InContainer(Instance, Bits != 0);
    else if (const auto* Float = CastField<FFloatProperty>(Property))
    {
        float Value;
        FMemory::Memcpy(&Value, &Bits, sizeof(Value));
        Float->SetPropertyValue_InContainer(Instance, Value);
    }
    else
        return -2;
    return 0;
}
