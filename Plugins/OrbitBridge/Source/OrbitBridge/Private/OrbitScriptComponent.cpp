#include "OrbitScriptComponent.h"

#include "Containers/StringConv.h"
#include "GameFramework/Actor.h"
#include "OrbitActors.h"
#include "OrbitCallFrame.h"
#include "OrbitManagedActor.h"
#include "OrbitManagedObject.h"
#include "OrbitScriptBuffer.h"
#include "OrbitScriptTypes.h"
#include "Templates/AlignmentTemplates.h"
#include "UObject/Class.h"
#include "UObject/ScriptInterface.h"
#include "UObject/UnrealType.h"

static thread_local FOrbitNativeParent* GOrbitParent = nullptr;

FOrbitNativeParent::FOrbitNativeParent(const UObject* Target, FStringView Method, TConstArrayView<uint8> Pins,
                                       TFunctionRef<bool(FOrbitCallFrame&)> Callback)
    : Owner(Target), Name(Method), Signature(Pins), Invoke(Callback), Previous(GOrbitParent)
{
    GOrbitParent = this;
}

FOrbitNativeParent::~FOrbitNativeParent()
{
    check(GOrbitParent == this);
    GOrbitParent = Previous;
}

bool FOrbitNativeParent::Call(const UObject* Target, FStringView Method, TConstArrayView<uint8> Pins, FOrbitCallFrame& Frame)
{
    auto* Scope = GOrbitParent;
    if (!Scope || Scope->bConsumed || Scope->Owner != Target || !Scope->Name.Equals(Method, ESearchCase::CaseSensitive) ||
        Scope->Signature.Num() != Pins.Num() || FMemory::Memcmp(Scope->Signature.GetData(), Pins.GetData(), Pins.Num()) != 0)
        return false;
    Scope->bConsumed = true;
    return Scope->Invoke(Frame);
}

// During a synchronous proxy call only the immediate script caller may be re-entered.
// The game-thread scope restores the previous caller after nested dispatch.
static thread_local FOrbitScriptDispatch* OrbitCallingScript = nullptr;

// ProcessEvent returns void. The caller can be an async continuation without
// an actor, or a different object than the one that receives the UFunction.
// Track the innermost synchronous proxy call, not just the receiver's frame.
namespace
{
struct FOrbitProxyStatus
{
    uint32 Mount = OrbitNative::FOrbitMountScope::Current();
    int32 Failure = 0;
};
thread_local FOrbitProxyStatus* GOrbitProxyStatus = nullptr;

void PreserveProxyFailure(int32 Status)
{
    if (GOrbitProxyStatus && !GOrbitProxyStatus->Failure &&
        GOrbitProxyStatus->Mount == OrbitNative::FOrbitMountScope::Current())
        GOrbitProxyStatus->Failure = Status;
}

int32 InvokeOrbitProxy(TFunctionRef<int32()> Invoke, FOrbitCallFrame* Frame)
{
    FOrbitProxyStatus Call;
    TGuardValue<FOrbitProxyStatus*> Guard(GOrbitProxyStatus, &Call);
    int32 Status = Invoke();
    if (Call.Failure) Status = Call.Failure;
    return Frame ? Frame->PreserveFailure(Status) : Status;
}
}

void FOrbitCallFrame::Reject(const UObject* Receiver, const TCHAR* Method, const TCHAR* Stage)
{
    if (IsInGameThread()) PreserveProxyFailure(-2);
    UE_LOG(LogTemp, Error, TEXT("Orbit call %s.%s failed during %s."),
           IsInGameThread() ? *GetPathNameSafe(Receiver) : TEXT("<off game thread>"), Method, Stage);
}

bool FOrbitCallFrame::TryInvoke(TFunctionRef<void()> Invoke)
{
    // Reuse the stack-scoped proxy status without opening a re-entrancy window.
    // A checked call owns its error. A nested failure cannot leak into an outer call.
    return IsInGameThread() && InvokeOrbitProxy([&]() { Invoke(); return 0; }, nullptr) == 0;
}

int32 FOrbitScriptDispatch::CallProxy(TFunctionRef<int32()> Invoke, FOrbitCallFrame* Frame)
{
    return OrbitCallingScript ? OrbitCallingScript->CallBlueprint(Invoke, Frame) : InvokeOrbitProxy(Invoke, Frame);
}

FOrbitComponentBinding* FOrbitComponentBinding::From(UActorComponent* Component)
{
    if (auto* Script = Cast<UOrbitScriptComponent>(Component))
        return Script;
    return Cast<UOrbitScriptSceneComponent>(Component);
}

UOrbitScriptComponent::UOrbitScriptComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = true;
    PrimaryComponentTick.bRunOnAnyThread = false;
}

UOrbitScriptSceneComponent::UOrbitScriptSceneComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = true;
    PrimaryComponentTick.bRunOnAnyThread = false;
}

IOrbitManagedOwner* UOrbitScriptComponent::GetManagedOwner() const
{
    auto* Actor = Cast<IOrbitManagedOwner>(GetOwner());
    return Actor && Actor->GetOrbitScriptBridge() == this ? Actor : nullptr;
}

#if WITH_EDITOR
bool UOrbitScriptComponent::CanEditChange(const FProperty* InProperty) const
{
    if (InProperty && InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UOrbitScriptComponent, ScriptType) &&
        (GetClass() != StaticClass() || GetManagedOwner()))
        return false;
    return Super::CanEditChange(InProperty);
}
#endif

void UOrbitScriptComponent::BeginPlay()
{
    // Super dispatches ReceiveBeginPlay on Blueprint children. Their inherited C# events
    // must be callable even if the owner bridge has not begun play yet.
    if (OrbitComponentType() && GetClass()->HasAnyClassFlags(CLASS_CompiledFromBlueprint))
        BindRegisteredActor(true);
    Super::BeginPlay();
    BeginScript();
}

void UOrbitScriptSceneComponent::BeginPlay()
{
    if (GetClass()->HasAnyClassFlags(CLASS_CompiledFromBlueprint))
        BindRegisteredActor(true);
    Super::BeginPlay();
    BeginScript();
}

void FOrbitComponentBinding::BeginScript()
{
    if (!IsInGameThread())
        return;
    if (ActorKey)
    {
        // The owner's bridge can bind a typed component before UE registers its
        // tick function. Registration re-applies bStartWithTickEnabled immediately
        // before BeginPlay. Reassert the binding decision without running Begin twice.
        if (!bDispatchTick)
            ConfigureScriptTick(false);
        return;
    }
    const uint64 RegisteredKey = OrbitNative::FindActorKey(OrbitComponent()->GetOwner());
    // Failed dynamic additions must not take their owner down with them.
    if (!BindRegisteredActor() && RegisteredKey && !OrbitComponentType())
        OrbitNative::DestroyActor(RegisteredKey);
}

bool FOrbitComponentBinding::BindRegisteredActor(bool bBeforeOwner)
{
    UActorComponent* Component = OrbitComponent();
    if (!IsInGameThread() || !IsValid(Component) || Component->IsBeingDestroyed())
        return false;
    if (ActorKey || (!Component->HasBegunPlay() && !bBeforeOwner))
        return true;
    const TCHAR* Type = OrbitComponentType();
    const FString Name = Type ? FString(Type) : ScriptName();
    if (Name.IsEmpty())
        return true;
    AActor* Owner = Component->GetOwner();
    if (const UClass* Required = OrbitRequiredOwner(); Required && (!IsValid(Owner) || !Owner->IsA(Required)))
    {
        // Tick retries late host registration. A mismatched owner cannot be repaired by remounting.
        if (!bOwnerRejected)
            UE_LOG(LogTemp, Error, TEXT("Orbit component %s [RequiresOwner] requires %s, found %s."),
                   *Component->GetPathName(), *Required->GetPathName(), *GetPathNameSafe(Owner ? Owner->GetClass() : nullptr));
        bOwnerRejected = true;
        return false;
    }
    bOwnerRejected = false;
    ActorKey = OrbitNative::RegisterScriptActor(Owner, AttemptedMount);
    if (!ActorKey)
        return false;
    AttemptedMount = static_cast<uint32>(ActorKey >> 32);

    TGuardValue<bool> Guard(ScriptDispatch.bDispatching, true);
    // UE does not guarantee a component order. The Actor's script constructor
    // needs its typed default components bound before its BeginPlay callback.
    auto InitialRepNotifies = MoveTemp(PendingScriptRepNotifies);
    if (GetManagedOwner())
    {
        for (UActorComponent* Part : TInlineComponentArray<UActorComponent*>(Owner))
        {
            if (!IsValid(Part) || !Part->IsRegistered() || Part->IsBeingDestroyed())
                continue;
            auto* Binding = From(Part);
            if (Binding && Binding->OrbitComponentType() && !Binding->BindRegisteredActor(true))
            {
                ActorKey = 0;
                return false;
            }
        }
    }
    if (!ActorKey || Component->IsBeingDestroyed())
        return false;
    TGuardValue<FOrbitScriptDispatch*> Caller(OrbitCallingScript, &ScriptDispatch);
    const int32 Result =
        OrbitNative::DispatchScript(ActorKey, Component->GetUniqueID(), OrbitNative::EScriptOperation::Begin, &Name, 0.f, 0);
    if (Result < 0)
    {
        ActorKey = 0;
        UE_LOG(LogTemp, Error, TEXT("Orbit script %s failed to start (%d)."), *Name, Result);
        return false;
    }
    // Begin result 1 means this script inherits the empty default Tick.
    if (ActorKey)
        ConfigureScriptTick(Result != 1);
    if (ActorKey && !InitialRepNotifies.IsEmpty())
    {
        // The managed instance is now fully registered. A notification may
        // synchronously destroy the actor or retire this binding.
        const uint64 BoundKey = ActorKey;
        TGuardValue<bool> AllowNotifications(ScriptDispatch.bDispatching, false);
        for (auto& Pending : InitialRepNotifies)
        {
            if (ActorKey != BoundKey || !IsValid(Component) || Component->IsBeingDestroyed())
                break;
            Pending.Invoke();
        }
    }
    return ActorKey != 0;
}

void FOrbitComponentBinding::DetachActor(uint64 Key)
{
    if (ActorKey == Key)
    {
        ActorKey = 0;
        ConfigureScriptTick(true);
    }
}

void FOrbitComponentBinding::ConfigureScriptTick(bool bEnabled)
{
    bDispatchTick = bEnabled;
    UActorComponent* Component = OrbitComponent();
    if (!IsValid(Component) || Component->IsBeingDestroyed())
        return;
    // Generated actor components inherit the bridge Tick unchanged. Match only the
    // exact exported type: a native or Blueprint subclass can have its own Tick.
    if (Component->GetClass() != UOrbitScriptComponent::StaticClass())
    {
#if defined(ORBIT_HAS_MANAGED_COMPONENTS)
        if (!Component->IsA<UOrbitScriptComponent>() || !OrbitComponentType() ||
            Component->GetClass() != OrbitFindManagedComponentClass(ScriptName()))
            return;
#else
        return;
#endif
    }
    if (!bEnabled && Component->IsComponentTickEnabled())
    {
        bSuspendedBridgeTick = true;
        Component->SetComponentTickEnabled(false);
    }
    else if (bEnabled && bSuspendedBridgeTick)
    {
        bSuspendedBridgeTick = false;
        Component->SetComponentTickEnabled(true);
    }
}

void UOrbitScriptComponent::TickComponent(float DeltaTime, ELevelTick TickType,
                                          FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    TickScript(DeltaTime);
}

void UOrbitScriptSceneComponent::TickComponent(float DeltaTime, ELevelTick TickType,
                                               FActorComponentTickFunction* ThisTickFunction)
{
    Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
    TickScript(DeltaTime);
}

void FOrbitComponentBinding::TickScript(float DeltaTime)
{
    UActorComponent* Component = OrbitComponent();
    if (!IsInGameThread() || ScriptDispatch.bDispatching || Component->IsBeingDestroyed())
        return;
    // A level actor can begin play before the host mounts, and can outlive a session.
    if (!ActorKey)
        BindRegisteredActor();
    if (!ActorKey || !bDispatchTick)
        return;
    TGuardValue<bool> Guard(ScriptDispatch.bDispatching, true);
    TGuardValue<FOrbitScriptDispatch*> Caller(OrbitCallingScript, &ScriptDispatch);
    const int32 Result = OrbitNative::DispatchScript(ActorKey, Component->GetUniqueID(), OrbitNative::EScriptOperation::Tick,
                                                     nullptr, DeltaTime, 0);
    if (Result < 0 && ActorKey)
    {
        ConfigureScriptTick(false);
        UE_LOG(LogTemp, Error, TEXT("Orbit script %s stopped ticking (%d)."), *ScriptName(), Result);
    }
}

int32 UOrbitScriptComponent::SendScriptEvent(const FString& Name, int32 Value)
{
    return DispatchNamedEvent(Name, Value);
}

int32 UOrbitScriptSceneComponent::SendScriptEvent(const FString& Name, int32 Value)
{
    return DispatchNamedEvent(Name, Value);
}

int32 FOrbitComponentBinding::DispatchNamedEvent(const FString& Name, int32 Value)
{
    if (!IsInGameThread() || !ActorKey || ScriptDispatch.bDispatching || OrbitComponent()->IsBeingDestroyed() || Name.IsEmpty())
        return -1;
    TGuardValue<bool> Guard(ScriptDispatch.bDispatching, true);
    TGuardValue<FOrbitScriptDispatch*> Caller(OrbitCallingScript, &ScriptDispatch);
    return OrbitNative::DispatchScript(ActorKey, OrbitComponent()->GetUniqueID(), OrbitNative::EScriptOperation::Event, &Name, 0.f,
                                       Value);
}

int32 FOrbitScriptDispatch::CallManaged(const UObject* Receiver, uint64 OwnerKey, uint32 ScriptId, int32 Index, int32 Value,
                                        FOrbitCallFrame* Frame)
{
    if (!IsInGameThread())
        return Frame ? -1 : 0;
    using OrbitNative::EScriptOperation;
    constexpr int32 First = static_cast<int32>(EScriptOperation::FirstFunction);
    int32 Result = 0;
    int32 Status = -1;
    if (OwnerKey && !bDispatching && Index >= 0 && Index <= MAX_int32 - First)
    {
        TGuardValue<bool> Guard(bDispatching, true);
        TGuardValue<FOrbitScriptDispatch*> Caller(OrbitCallingScript, this);
        const EScriptOperation Operation = Frame ? EScriptOperation::CallFrame : static_cast<EScriptOperation>(First + Index);
        Result = OrbitNative::DispatchScript(OwnerKey, ScriptId, Operation, nullptr, 0.f, Frame ? Index : Value, Frame, &Status);
    }
    if (Status == 0) return Result;
    if (Status == -1)
        UE_LOG(LogTemp, Error, TEXT("Orbit call rejected on %s (slot %d). Check the live binding and reentrancy."),
               *GetPathNameSafe(Receiver), Index);
    PreserveProxyFailure(Status);
    // Scalar blueprints have no status pin. Never expose interop status as gameplay data.
    return Frame ? Status : 0;
}

int32 FOrbitScriptDispatch::CallBlueprint(TFunctionRef<int32()> Invoke, FOrbitCallFrame* Frame)
{
    if (!IsInGameThread() || BlueprintDepth >= 16)
        return -1;
    // A Blueprint override can synchronously call its C# parent through the UE event thunk.
    TGuardValue<int32> Depth(BlueprintDepth, BlueprintDepth + 1);
    TGuardValue<bool> AllowParent(bDispatching, false);
    TGuardValue<FOrbitCallFrame*> Scope(ActiveFrame, Frame ? Frame : ActiveFrame);
    return InvokeOrbitProxy(Invoke, Frame);
}

void FOrbitComponentBinding::NotifyScriptReplication(int32 Index)
{
    NotifyScriptReplication(Index, [this, Index]() { CallScriptFunction(Index, 0); });
}

void FOrbitComponentBinding::NotifyScriptReplication(int32 Index, TFunction<void()> Callback)
{
    if (!IsInGameThread() || Index < 0 || !Callback)
        return;
    auto* Component = OrbitComponent();
    if (!IsValid(Component) || Component->IsBeingDestroyed() || Component->IsTemplate())
        return;
    if (IsScriptBound())
    {
        Callback();
        return;
    }
    // Before BeginPlay retain the first old value for each slot. The current
    // property is read from UE when the managed instance is ready.
    if (!AttemptedMount && !PendingScriptRepNotifies.ContainsByPredicate(
        [Index](const FPendingNotify& Item) { return Item.Slot == Index; }))
        PendingScriptRepNotifies.Add(FPendingNotify{Index, MoveTemp(Callback)});
}

int32 FOrbitComponentBinding::CallScriptFunction(int32 Index, int32 Value)
{
    if (!IsInGameThread())
        return 0;
    UActorComponent* Component = OrbitComponent();
    return ScriptDispatch.CallManaged(Component, Component->IsBeingDestroyed() ? 0 : ActorKey, Component->GetUniqueID(), Index, Value);
}

int32 FOrbitComponentBinding::CallScriptFrame(int32 Index, FOrbitCallFrame& Frame)
{
    if (!IsInGameThread())
        return -1;
    UActorComponent* Component = OrbitComponent();
    return ScriptDispatch.CallManaged(Component, Component->IsBeingDestroyed() ? 0 : ActorKey, Component->GetUniqueID(), Index, 0, &Frame);
}

void FOrbitComponentBinding::PreserveScriptFailure(int32 Error)
{
    if (ScriptDispatch.ActiveFrame)
        ScriptDispatch.ActiveFrame->PreserveFailure(Error);
}

int32 IOrbitObjectBinding::CallScriptFunction(int32 Index, int32 Value)
{
    uint64 Key = 0;
    OrbitNative::TrackObject(Cast<UObject>(this), &Key);
    return ScriptDispatch.CallManaged(Cast<UObject>(this), Key, 0, Index, Value);
}

int32 IOrbitObjectBinding::CallScriptFrame(int32 Index, FOrbitCallFrame& Frame)
{
    uint64 Key = 0;
    OrbitNative::TrackObject(Cast<UObject>(this), &Key);
    return ScriptDispatch.CallManaged(Cast<UObject>(this), Key, 0, Index, 0, &Frame);
}

int32 FOrbitComponentBinding::ReadReference(const FOrbitComponentReference& Reference, uint64& Out) const
{
    if (Reference.ComponentName.IsNone())
        return -2;
    const FString Name = Reference.ComponentName.ToString();
    return OrbitNative::FindSceneComponent(ActorKey, *Name, Name.Len(), &Out);
}

int32 UOrbitScriptComponent::ReadScriptValue(int32 Slot, uint64& Out) const
{
    if (const IOrbitManagedOwner* Actor = GetManagedOwner())
        return Actor->ReadScriptValue(Slot, Out);
    Out = 0;
    return Slot == -1 ? 0 : -2;
}

int32 UOrbitScriptComponent::WriteScriptValue(int32 Slot, uint32 Bits)
{
    IOrbitManagedOwner* Actor = GetManagedOwner();
    return Actor ? Actor->WriteScriptValue(Slot, Bits) : -2;
}

int32 UOrbitScriptComponent::TransferScriptValue(int32 Slot, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    IOrbitManagedOwner* Actor = GetManagedOwner();
    return Actor ? Actor->TransferScriptValue(Slot, Kind, Data, Count, bWrite) : -2;
}

int32 UOrbitScriptComponent::InvokeScriptEvent(int32 Slot, int32 Argument, int32& Out)
{
    IOrbitManagedOwner* Actor = GetManagedOwner();
    return Actor ? Actor->InvokeScriptEvent(Slot, Argument, Out) : -2;
}

int32 UOrbitScriptComponent::InvokeScriptFrame(int32 Slot, FOrbitCallFrame& Frame)
{
    IOrbitManagedOwner* Actor = GetManagedOwner();
    return Actor ? Actor->InvokeScriptFrame(Slot, Frame) : -2;
}

int32 FOrbitComponentBinding::DispatchBlueprint(int32 Slot, int32 Argument, int32& Out)
{
    if (!ActorKey)
        return -1;
    return ScriptDispatch.CallBlueprint([&] { return InvokeScriptEvent(Slot, Argument, Out); });
}

int32 FOrbitComponentBinding::DispatchBlueprint(int32 Slot, FOrbitCallFrame& Frame)
{
    if (!ActorKey)
        return -1;
    return ScriptDispatch.CallBlueprint([&] { return InvokeScriptFrame(Slot, Frame); }, &Frame);
}

int32 IOrbitObjectBinding::DispatchBlueprint(int32 Slot, int32 Argument, int32& Out)
{
    return ScriptDispatch.CallBlueprint([&] { return InvokeScriptEvent(Slot, Argument, Out); });
}

int32 IOrbitObjectBinding::DispatchBlueprint(int32 Slot, FOrbitCallFrame& Frame)
{
    return ScriptDispatch.CallBlueprint([&] { return InvokeScriptFrame(Slot, Frame); }, &Frame);
}

template <typename F> static int32 WithScriptOwner(uint64 OwnerKey, uint32 ScriptId, F&& Invoke, uint64* Self = nullptr)
{
    if (!ScriptId)
    {
        auto* Object = Cast<IOrbitObjectBinding>(OrbitNative::ResolveTrackedObject(OwnerKey));
        return Object ? Invoke(*Object) : -1;
    }
    AActor* Actor = OrbitNative::ResolveActor(OwnerKey);
    if (!Actor)
        return -1;
    for (UActorComponent* Part : Actor->GetComponents())
    {
        if (!IsValid(Part) || Part->GetUniqueID() != ScriptId || Part->IsBeingDestroyed())
            continue;
        auto* Script = FOrbitComponentBinding::From(Part);
        if (!Script)
            return -1;
        if (Self)
            return Script->OrbitComponentType() ? OrbitNative::TrackActorComponent(Part, Self) : -2;
        return Invoke(*Script);
    }
    return -1;
}

int32 CDECL OrbitNative::ReadScriptValue(uint64 OwnerKey, uint32 ScriptId, int32 Slot, uint64* Out)
{
    if (!Out)
        return -1;
    // Slot -1 is the schema, -2 is the native component handle for this script instance.
    return WithScriptOwner(OwnerKey, ScriptId, [&](const auto& Script) { return Script.ReadScriptValue(Slot, *Out); },
                           Slot == -2 ? Out : nullptr);
}

int32 CDECL OrbitNative::WriteScriptValue(uint64 OwnerKey, uint32 ScriptId, int32 Slot, uint32 Bits)
{
    // Slot -3 updates the tick policy on the existing binding after a committed
    // DLL or method update. Do not rerun BeginPlay or mutate a gameplay property.
    if (Slot == -3)
    {
        if (!ScriptId || Bits > 1)
            return -2;
        return WithScriptOwner(OwnerKey, ScriptId, [&](auto& Script) -> int32
        {
            if constexpr (std::is_same_v<std::remove_reference_t<decltype(Script)>, FOrbitComponentBinding>)
            {
                if (!Script.IsScriptBound())
                    return -1;
                Script.ConfigureScriptTick(Bits != 0);
                return 0;
            }
            else
                return -2;
        });
    }
    return WithScriptOwner(OwnerKey, ScriptId, [&](auto& Script) { return Script.WriteScriptValue(Slot, Bits); });
}

int32 CDECL OrbitNative::TransferScriptValue(uint64 OwnerKey, uint32 ScriptId, int32 Slot, int32 Kind, void* Data,
                                             int32 Count, uint8 Write)
{
    if (Write > 1)
        return -2;
    return WithScriptOwner(OwnerKey, ScriptId, [&](auto& Script)
    {
        return Script.TransferScriptValue(Slot, Kind, Data, Count, Write != 0);
    });
}

int32 CDECL OrbitNative::InvokeScriptEvent(uint64 OwnerKey, uint32 ScriptId, int32 Slot, int32 Argument, int32* Out)
{
    if (!Out)
        return -1;
    return WithScriptOwner(OwnerKey, ScriptId, [&](auto& Script) { return Script.DispatchBlueprint(Slot, Argument, *Out); });
}

FOrbitCallFrame* CDECL OrbitNative::NewScriptFrame()
{
    return IsInGameThread() ? new FOrbitCallFrame : nullptr;
}

void CDECL OrbitNative::DeleteScriptFrame(FOrbitCallFrame* Frame)
{
    delete Frame;
}

int32 CDECL OrbitNative::TransferScriptArgument(FOrbitCallFrame* Frame, int32 Index, int32 Kind, void* Data,
                                                int32 Count, uint8 Write)
{
    if (!IsInGameThread() || !Frame || Write > 1)
        return -2;
    return Frame->Transfer(Index, Kind, Data, Count, Write != 0);
}

int32 CDECL OrbitNative::InvokeScriptFrame(uint64 OwnerKey, uint32 ScriptId, int32 Slot, FOrbitCallFrame* Frame)
{
    if (!Frame)
        return -1;
    return WithScriptOwner(OwnerKey, ScriptId, [&](auto& Script) { return Script.DispatchBlueprint(Slot, *Frame); });
}

void FOrbitComponentBinding::EndScript(EEndPlayReason::Type EndPlayReason)
{
    // Destroy can be called from inside a script callback, including BeginPlay.
    PendingScriptRepNotifies.Reset();
    const uint64 RetiredKey = ActorKey;
    ActorKey = 0;
    AttemptedMount = 0;
    if (IsInGameThread())
        ConfigureScriptTick(true);
    if (IsInGameThread() && RetiredKey)
    {
        const int32 Result = OrbitNative::DispatchScript(RetiredKey, OrbitComponent()->GetUniqueID(), OrbitNative::EScriptOperation::End,
                                                         nullptr, 0.f, static_cast<int32>(EndPlayReason));
        if (Result < 0)
            UE_LOG(LogTemp, Error, TEXT("Orbit script %s failed to end (%d)."), *ScriptName(), Result);
    }
}

void UOrbitScriptComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    EndScript(EndPlayReason);
    if (AActor* Actor = GetOwner(); IsValid(Actor))
        for (UObject* Object : NetworkObjects)
            if (IsValid(Object) && Actor->IsReplicatedSubObjectRegistered(Object))
                Actor->RemoveReplicatedSubObject(Object);
    NetworkObjects.Reset();
    Super::EndPlay(EndPlayReason);
}

void UOrbitScriptSceneComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    EndScript(EndPlayReason);
    Super::EndPlay(EndPlayReason);
}

namespace
{
constexpr int32 MaxScriptElements = 65536;

bool ValidBuffer(const void* Data, int32 Count)
{
    return Count >= 0 && Count <= MaxScriptElements && (!Count || Data);
}

template <typename T> int32 CopyElements(const T* Source, int32 Length, void* Data, int32 Count)
{
    if (Length > MaxScriptElements)
        return -4;
    if (Length && Length <= Count)
        FMemory::Memcpy(Data, Source, Length * sizeof(T));
    return Length;
}

bool ValidScriptString(const TCHAR* Text, int32 Length)
{
    static_assert(sizeof(TCHAR) == 2);
    for (int32 Index = 0; Index < Length; ++Index)
    {
        if (!Text[Index] || StringConv::IsLowSurrogate(Text[Index]))
            return false;
        if (StringConv::IsHighSurrogate(Text[Index]) && (++Index == Length || !StringConv::IsLowSurrogate(Text[Index])))
            return false;
    }
    return true;
}

bool ValidScriptEnum(const UEnum* Type, uint8 Byte)
{
    // UHT appends a MAX sentinel that has no corresponding C# enum member.
    const int32 Index = Type ? Type->GetIndexByValue(Byte) : INDEX_NONE;
    return Index != INDEX_NONE && Index < Type->NumEnums() - 1;
}
} // namespace

int32 FOrbitScriptBuffer::Transfer(FString& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    if (Kind != 1 || !ValidBuffer(Data, Count) || (Count && !IsAligned(Data, alignof(TCHAR))))
        return -2;
    const TCHAR* Text = bWrite ? static_cast<const TCHAR*>(Data) : *Value;
    const int32 Length = bWrite ? Count : Value.Len();
    if (Length > MaxScriptElements || !ValidScriptString(Text, Length))
        return -4;
    if (!bWrite)
        return CopyElements(Text, Length, Data, Count);
    Value = Count ? FString(Count, Text) : FString();
    return 0;
}

int32 FOrbitScriptBuffer::Transfer(double& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    if (Kind != DoubleKind || !ValidBuffer(Data, Count) || (bWrite && Count != 1))
        return -2;
    if (!bWrite)
        return FMath::IsFinite(Value) ? CopyElements(&Value, 1, Data, Count) : -4;
    double Next;
    FMemory::Memcpy(&Next, Data, sizeof(Next));
    if (!FMath::IsFinite(Next))
        return -4;
    Value = Next;
    return 0;
}

int32 FOrbitScriptBuffer::Transfer(FVector& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    if (Kind != 2 || !ValidBuffer(Data, Count) || (bWrite && Count != 3))
        return -2;
    double XYZ[3];
    if (bWrite)
        FMemory::Memcpy(XYZ, Data, sizeof(XYZ));
    else
    {
        XYZ[0] = Value.X;
        XYZ[1] = Value.Y;
        XYZ[2] = Value.Z;
    }
    if (!FMath::IsFinite(XYZ[0]) || !FMath::IsFinite(XYZ[1]) || !FMath::IsFinite(XYZ[2]))
        return -4;
    if (!bWrite)
        return CopyElements(XYZ, 3, Data, Count);
    Value = FVector(XYZ[0], XYZ[1], XYZ[2]);
    return 0;
}

int32 FOrbitScriptBuffer::Transfer(TArray<int32>& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    if (Kind != 3 || !ValidBuffer(Data, Count))
        return -2;
    if (!bWrite)
        return CopyElements(Value.GetData(), Value.Num(), Data, Count);
    Value.SetNumUninitialized(Count, EAllowShrinking::No);
    if (Count)
        FMemory::Memcpy(Value.GetData(), Data, Count * sizeof(int32));
    return 0;
}

int32 FOrbitScriptBuffer::Transfer(TObjectPtr<UObject>& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    if (Kind != 9 || !ValidBuffer(Data, Count) || (bWrite && Count != 1))
        return -2;
    uint64 Key = 0;
    if (!bWrite)
    {
        UObject* Object = Value.Get();
        if (IsValid(Object) && OrbitNative::TrackObject(Object, &Key) != 0)
            return -3;
        return CopyElements(&Key, 1, Data, Count);
    }
    FMemory::Memcpy(&Key, Data, sizeof(Key));
    UObject* Object = Key ? OrbitNative::ResolveTrackedObject(Key) : nullptr;
    if (Key && !Object)
        return -1;
    Value = Object;
    return 0;
}

bool FOrbitScriptBuffer::IsManagedActorClass(const UClass* Type)
{
    return Type && Type->IsChildOf(AActor::StaticClass()) && Type->ImplementsInterface(UOrbitManagedOwner::StaticClass());
}

bool FOrbitScriptBuffer::IsManagedComponentClass(const UClass* Type)
{
    return Type && (Type->IsChildOf(UOrbitScriptComponent::StaticClass()) ||
                    Type->IsChildOf(UOrbitScriptSceneComponent::StaticClass()));
}

bool FOrbitScriptBuffer::IsLiveComponent(UActorComponent* Component)
{
    if (!IsValid(Component) || Component->IsBeingDestroyed())
        return false;
    const AActor* Owner = Component->GetOwner();
    const auto* Binding = FOrbitComponentBinding::From(Component);
    return IsValid(Owner) && !Owner->IsActorBeingDestroyed() && Binding && Binding->OrbitComponentType() &&
           Binding->IsScriptBound();
}

namespace
{
// The actor bridge and legacy script wrappers also derive from UOrbitScriptComponent.
// Only a live [UClass] component has both a component handle and its own script.
UActorComponent* ResolveScriptComponent(uint64 Key)
{
    auto* Component = OrbitNative::ResolveActorComponent(Key);
    return FOrbitScriptBuffer::IsLiveComponent(Component) ? Component : nullptr;
}
}

int32 FOrbitScriptBuffer::TransferTypedObject(const FProperty* Property, void* Address, int32 Kind, void* Data,
                                             int32 Count, bool bWrite)
{
    // The generated field may point to a forward-declared class, including a mutual reference.
    const auto* Field = CastField<FObjectProperty>(Property);
    if (!Address || !Field || !Field->PropertyClass)
        return -2;
    auto TransferChecked = [&]<typename T>(T* Current) -> int32
    {
        TObjectPtr<T> Value = Current;
        const int32 Result = Transfer(Value, Kind, Data, Count, bWrite);
        if (Result || !bWrite)
            return Result;
        // Resolve and validate before replacing the previously published value.
        if (Value && !Value->IsA(Field->PropertyClass))
            return -4;
        Field->SetObjectPropertyValue(Address, Value.Get());
        return 0;
    };
    UObject* Current = bWrite ? nullptr : Field->GetObjectPropertyValue(Address);
    if (IsManagedActorClass(Field->PropertyClass))
        return TransferChecked(Cast<AActor>(Current));
    if (IsManagedComponentClass(Field->PropertyClass))
        return TransferChecked(Cast<UActorComponent>(Current));
    if (Field->PropertyClass->ImplementsInterface(UOrbitObjectBinding::StaticClass()))
        return TransferChecked(Current);
    return -2;
}

int32 FOrbitScriptBuffer::TransferWeak(const FProperty* Property, void* Address, int32 Kind, void* Data, int32 Count,
                                       bool bWrite)
{
    const auto* Field = CastField<FWeakObjectProperty>(Property);
    if (!Field || !Field->PropertyClass || !Address || Kind != WeakKind || !ValidBuffer(Data, Count) ||
        (bWrite && Count != 1))
        return -2;

    // A weak field never acquires ownership. Its declared class selects the same world key space as the proxy.
    UClass* Target = Field->PropertyClass.Get();
    const bool bActor = Target->IsChildOf<AActor>();
    const bool bComponent = Target->IsChildOf<UActorComponent>();
    uint64 Key = 0;
    if (!bWrite)
    {
        UObject* Object = Field->GetPropertyValue(Address).Get();
        if (Object && !Object->IsA(Target))
            return -4;
        if (Object && bActor)
        {
            auto* Actor = CastChecked<AActor>(Object);
            if (!Actor->IsActorBeingDestroyed())
            {
                Key = OrbitNative::BorrowActor(Actor);
                if (!Key)
                    return -3;
            }
        }
        else if (Object && bComponent)
        {
            auto* Component = CastChecked<UActorComponent>(Object);
            // Native scene components have no script binding. A destroyed owner invalidates the weak read.
            if (!IsManagedComponentClass(Target) || IsLiveComponent(Component))
            {
                const int32 Result = OrbitNative::TrackActorComponent(Component, &Key);
                if (Result != 0 && Result != -1)
                    return Result;
            }
        }
        else if (Object && OrbitNative::TrackObject(Object, &Key) != 0)
            return -3;
        return CopyElements(&Key, 1, Data, Count);
    }

    FMemory::Memcpy(&Key, Data, sizeof(Key));
    UObject* Next = nullptr;
    if (Key)
    {
        if (bActor)
            Next = OrbitNative::ResolveActor(Key);
        else if (bComponent)
            Next = IsManagedComponentClass(Target) ? ResolveScriptComponent(Key) : OrbitNative::ResolveActorComponent(Key);
        else
            Next = OrbitNative::ResolveTrackedObject(Key);
        if (!Next)
            return -1;
        if (!Next->IsA(Target))
            return -4;
    }
    // Explicitly clear stale serial numbers on a null write, even when Get() was already null.
    Field->SetPropertyValue(Address, FWeakObjectPtr(Next));
    return 0;
}

int32 FOrbitScriptBuffer::TransferInterfaceValue(UClass* Interface, FScriptInterface& Value, void* Data, int32 Count, bool bWrite)
{
    // The handle namespaces are distinct. Only an all-zero packet means no target.
    static_assert(PLATFORM_LITTLE_ENDIAN);
    constexpr int32 Size = 1 + sizeof(uint64);
    constexpr uint8 ActorTag = 1, ComponentTag = 2, ObjectTag = 3;
    if (!IsInGameThread() || !ValidBuffer(Data, Count) || (bWrite && Count != Size))
        return -2;
    if (!IsValid(Interface) || Interface == UInterface::StaticClass() ||
        !Interface->HasAllClassFlags(CLASS_Interface | CLASS_Native))
        return -2;

    uint64 Key = 0;
    uint8 Packet[Size] = {};
    UObject* Object = nullptr;
    if (bWrite)
    {
        FMemory::Memcpy(Packet, Data, Size);
        FMemory::Memcpy(&Key, Packet + 1, sizeof(Key));
        if ((Packet[0] == 0) != (Key == 0))
            return -4;
        switch (Packet[0])
        {
        case 0: break;
        case ActorTag: Object = OrbitNative::ResolveActor(Key); break;
        case ComponentTag: Object = OrbitNative::ResolveActorComponent(Key); break;
        case ObjectTag: Object = OrbitNative::ResolveTrackedObject(Key); break;
        default: return -4;
        }
        if (Key && !Object)
            return -1;
    }
    else
        Object = Value.GetObject();

    void* Native = nullptr;
    uint8 Tag = 0;
    if (Object)
    {
        if (!IsValid(Object) || Object->IsTemplate())
            return -1;
        if (!Object->GetClass()->ImplementsInterface(Interface))
            return -4;
        // Blueprint-only implementations have an object but no native interface
        // address. They cannot be represented by a managed interface instance.
        Native = Object->GetNativeInterfaceAddress(Interface);
        if (!Native || (!bWrite && Value.GetInterface() != Native))
            return -4;
        if (auto* Actor = Cast<AActor>(Object))
        {
            auto* Owner = Cast<IOrbitManagedOwner>(Actor);
            auto* Bridge = Owner ? Owner->GetOrbitScriptBridge() : nullptr;
            if (!IsValid(Bridge) || Bridge->GetOwner() != Actor || Bridge->IsBeingDestroyed() || !Bridge->IsScriptBound())
                return -4;
            Tag = ActorTag;
            if (!bWrite)
                Key = OrbitNative::FindActorKey(Actor);
        }
        else if (auto* Component = Cast<UActorComponent>(Object))
        {
            if (!FOrbitScriptBuffer::IsLiveComponent(Component))
                return -4;
            Tag = ComponentTag;
            if (!bWrite && OrbitNative::TrackActorComponent(Component, &Key) != 0)
                return -1;
        }
        else
        {
            const auto* Managed = Cast<IOrbitObjectBinding>(Object);
            const TCHAR* Type = Managed ? Managed->OrbitManagedType() : nullptr;
            if (!Type || !*Type)
                return -4;
            Tag = ObjectTag;
            if (!bWrite && OrbitNative::TrackObject(Object, &Key) != 0)
                return -1;
        }
        if (!Key)
            return -1;
    }
    if (bWrite)
    {
        if (Tag != Packet[0])
            return -4;
        Value = FScriptInterface(Object, Native);
        return 0;
    }
    Packet[0] = Tag;
    FMemory::Memcpy(Packet + 1, &Key, sizeof(Key));
    return CopyElements(Packet, Size, Data, Count);
}

int32 FOrbitScriptBuffer::TransferInterface(const FProperty* Property, void* Address, int32 Kind, void* Data,
                                           int32 Count, bool bWrite)
{
    const auto* Field = CastField<FInterfaceProperty>(Property);
    if (Kind != InterfaceKind || !Field || !Address) return -2;
    FScriptInterface Value = bWrite ? FScriptInterface{} : Field->GetPropertyValue(Address);
    int32 Result = TransferInterfaceValue(Field->InterfaceClass, Value, Data, Count, bWrite);
    if (bWrite && Result == 0) Field->SetPropertyValue(Address, Value);
    return Result;
}

bool FOrbitCallFrame::PutInterface(int32 Index, UClass* Contract, const FScriptInterface& Value)
{
    FInterfaceValue Packet;
    FScriptInterface Input = Value;
    return FOrbitScriptBuffer::TransferInterfaceValue(Contract, Input, Packet.Bytes, sizeof(Packet.Bytes), false) == sizeof(Packet.Bytes) &&
           Store(Index, Packet);
}

bool FOrbitCallFrame::GetInterface(int32 Index, UClass* Contract, FScriptInterface& Value) const
{
    const auto* Packet = Find<FInterfaceValue>(Index);
    if (!Packet) return false;
    auto Copy = *Packet;
    return FOrbitScriptBuffer::TransferInterfaceValue(Contract, Value, Copy.Bytes, sizeof(Copy.Bytes), true) == 0;
}

int32 FOrbitScriptBuffer::Transfer(TObjectPtr<AActor>& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    if (Kind != 4 || !ValidBuffer(Data, Count) || (bWrite && Count != 1))
        return -2;
    uint64 Key = 0;
    if (!bWrite)
    {
        AActor* Actor = Value.Get();
        if (IsValid(Actor) && !Actor->IsActorBeingDestroyed())
        {
            Key = OrbitNative::BorrowActor(Actor);
            if (!Key)
                return -3;
        }
        return CopyElements(&Key, 1, Data, Count);
    }
    FMemory::Memcpy(&Key, Data, sizeof(Key));
    AActor* Actor = Key ? OrbitNative::ResolveActor(Key) : nullptr;
    if (Key && !Actor)
        return -1;
    Value = Actor;
    return 0;
}

int32 FOrbitScriptBuffer::Transfer(TObjectPtr<UActorComponent>& Value, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    if (Kind != ComponentKind || !ValidBuffer(Data, Count) || (bWrite && Count != 1))
        return -2;
    uint64 Key = 0;
    if (!bWrite)
    {
        if (IsLiveComponent(Value.Get()) && OrbitNative::TrackActorComponent(Value.Get(), &Key) != 0)
            return -3;
        return CopyElements(&Key, 1, Data, Count);
    }
    FMemory::Memcpy(&Key, Data, sizeof(Key));
    auto* Component = Key ? ResolveScriptComponent(Key) : nullptr;
    if (Key && !Component)
        return -1;
    Value = Component;
    return 0;
}

int32 FOrbitScriptBuffer::TransferEnum(const UEnum* Type, uint8& Byte, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    if (Kind != 5 || !Type || !ValidBuffer(Data, Count) || (bWrite && Count != 1))
        return -2;
    const uint8 Raw = bWrite ? *static_cast<uint8*>(Data) : Byte;
    if (!ValidScriptEnum(Type, Raw))
        return -4;
    if (!bWrite)
        return CopyElements(&Raw, 1, Data, Count);
    Byte = Raw;
    return 0;
}

bool FOrbitCallFrame::Put(int32 Index, const FString& Value)
{
    return Value.Len() <= MaxScriptElements && ValidScriptString(*Value, Value.Len()) && Store(Index, Value);
}

bool FOrbitCallFrame::Put(int32 Index, const FVector& Value)
{
    return !Value.ContainsNaN() && Store(Index, Value);
}

bool FOrbitCallFrame::Put(int32 Index, const TArray<int32>& Value)
{
    return Value.Num() <= MaxScriptElements && Store(Index, Value);
}

bool FOrbitCallFrame::Put(int32 Index, const TMap<int32, int32>& Value)
{
    return Value.Num() <= (MaxScriptElements - 4) / 8 && Store(Index, Value);
}

bool FOrbitCallFrame::Put(int32 Index, const TSet<int32>& Value)
{
    return Value.Num() <= (MaxScriptElements - 4) / 4 && Store(Index, Value);
}

bool FOrbitCallFrame::Put(int32 Index, AActor* Value)
{
    // A Blueprint can pass an actor before any managed query has seen it.
    // Borrowing preserves existing ownership and never starts a script.
    const uint64 Key = Value ? OrbitNative::BorrowActor(Value) : 0;
    return (!Value || Key) && Store(Index, Key);
}

bool FOrbitCallFrame::Get(int32 Index, AActor*& Out) const
{
    const auto* Key = Find<uint64>(Index);
    if (!Key)
        return false;
    AActor* Actor = *Key ? OrbitNative::ResolveActor(*Key) : nullptr;
    if (*Key && !Actor)
        return false;
    Out = Actor;
    return true;
}

bool FOrbitCallFrame::Put(int32 Index, UActorComponent* Value)
{
    uint64 Key = 0;
    if (FOrbitScriptBuffer::IsLiveComponent(Value) && OrbitNative::TrackActorComponent(Value, &Key) != 0)
        return false;
    return Store(Index, FComponentValue{Key});
}

// The managed script channel requires an attached script. Native reference pins
// accept any live component tracked by this world, including engine defaults.
bool FOrbitCallFrame::PutNativeComponent(int32 Index, UActorComponent* Value)
{
    uint64 Key = 0;
    return (!Value || OrbitNative::TrackActorComponent(Value, &Key) == 0) && Store(Index, FComponentValue{Key});
}

bool FOrbitCallFrame::GetNativeComponent(int32 Index, UActorComponent*& Out) const
{
    const auto* Value = Find<FComponentValue>(Index);
    if (!Value) return false;
    Out = Value->Key ? OrbitNative::ResolveActorComponent(Value->Key) : nullptr;
    return !Value->Key || Out != nullptr;
}

bool FOrbitCallFrame::Get(int32 Index, UActorComponent*& Out) const
{
    const auto* Value = Find<FComponentValue>(Index);
    if (!Value)
        return false;
    auto* Component = Value->Key ? ResolveScriptComponent(Value->Key) : nullptr;
    if (Value->Key && !Component)
        return false;
    Out = Component;
    return true;
}

bool FOrbitCallFrame::Put(int32 Index, UObject* Value)
{
    uint64 Key;
    return OrbitNative::TrackObject(Value, &Key) == 0 && Store(Index, FObjectValue{Key});
}

bool FOrbitCallFrame::Get(int32 Index, UObject*& Out) const
{
    const auto* Value = Find<FObjectValue>(Index);
    if (!Value)
        return false;
    UObject* Object = Value->Key ? OrbitNative::ResolveTrackedObject(Value->Key) : nullptr;
    if (Value->Key && !Object)
        return false;
    Out = Object;
    return true;
}

bool FOrbitCallFrame::Put(int32 Index, int32 Value)
{
    return Store(Index, Value);
}

bool FOrbitCallFrame::Put(int32 Index, float Value)
{
    return FMath::IsFinite(Value) && Store(Index, Value);
}

bool FOrbitCallFrame::Put(int32 Index, double Value)
{
    return FMath::IsFinite(Value) && Store(Index, Value);
}

bool FOrbitCallFrame::Put(int32 Index, bool Value)
{
    return Store(Index, Value);
}

bool FOrbitCallFrame::PutSoftValue(int32 Index, FOrbitSoftType Type, const FString& Path)
{
    const auto* Previous = Find<FSoftValue>(Index);
    return (!Previous || Previous->Matches(Type)) && Type.Accepts(Path) &&
           Store(Index, FSoftValue{Type.Base, Type.Kind, Path});
}

bool FOrbitCallFrame::GetSoftValue(int32 Index, FOrbitSoftType Type, FString& Path) const
{
    const auto* Entry = Find<FSoftValue>(Index);
    if (!Entry || !Entry->Matches(Type) || !Type.Accepts(Entry->Path))
        return false;
    Path = Entry->Path;
    return true;
}

bool FOrbitCallFrame::PutClassValue(int32 Index, UClass* Base, UClass* Value)
{
    const auto* Previous = Find<FClassValue>(Index);
    if (Previous && (Previous->Base.IsStale() || (Previous->Base.IsValid() && Previous->Base.Get() != Base)))
        return false;
    return OrbitNative::IsClassValue(Base, Value) && Store(Index, FClassValue{Base, Value});
}

bool FOrbitCallFrame::GetClassValue(int32 Index, UClass* Base, UClass*& Value) const
{
    const auto* Entry = Find<FClassValue>(Index);
    if (!Entry || Entry->Base.IsStale() || Entry->Value.IsStale() ||
        (Entry->Base.IsValid() && Entry->Base.Get() != Base) || !OrbitNative::IsClassValue(Base, Entry->Value.Get()))
        return false;
    Value = Entry->Value.Get();
    return true;
}

bool FOrbitCallFrame::PutMappedEnum(int32 Index, uint8 Byte)
{
    const auto* Previous = Find<FEnumValue>(Index);
    return Byte != MAX_uint8 && (!Previous || !Previous->Type) && Store(Index, FEnumValue{nullptr, Byte});
}

bool FOrbitCallFrame::GetMappedEnum(int32 Index, uint8& Byte) const
{
    const auto* Value = Find<FEnumValue>(Index);
    if (!Value || Value->Type)
        return false;
    Byte = Value->Byte;
    return true;
}

bool FOrbitCallFrame::PutEnum(int32 Index, const UEnum* Type, uint8 Byte)
{
    const auto* Previous = Find<FEnumValue>(Index);
    if ((Previous && Previous->Type && Type != Previous->Type) || !ValidScriptEnum(Type, Byte))
        return false;
    return Store(Index, FEnumValue{Type, Byte});
}

bool FOrbitCallFrame::GetEnum(int32 Index, const UEnum* Type, uint8& Out) const
{
    const auto* Value = Find<FEnumValue>(Index);
    if (!Value || (Value->Type && Value->Type != Type) || !ValidScriptEnum(Type, Value->Byte))
        return false;
    Out = Value->Byte;
    return true;
}

const FOrbitCallFrame::FStructValue* FOrbitCallFrame::FindStruct(int32 Index, UScriptStruct* Type, bool bArray) const
{
    const auto* Value = Find<FStructValue>(Index);
    return Value && Type && Value->bArray == bArray && (!Value->Type || Value->Type == Type) ? Value : nullptr;
}

bool FOrbitCallFrame::PutPayload(int32 Index, UScriptStruct* Type, bool bArray, const TArray<uint8>& Bytes)
{
    if (!Type || Bytes.IsEmpty() || Bytes.Num() > MaxScriptElements ||
        (Find<FStructValue>(Index) && !FindStruct(Index, Type, bArray)))
        return false;
    return Store(Index, FStructValue{Type, bArray, Bytes});
}

bool FOrbitCallFrame::GetPayload(int32 Index, UScriptStruct* Type, bool bArray, TArray<uint8>& Bytes) const
{
    const auto* Value = FindStruct(Index, Type, bArray);
    // Validate every output before any K2 ref pin can observe the packet.
    if (!Value || !FOrbitScriptBuffer::DecodeStruct(Type, bArray, Value->Bytes, nullptr))
        return false;
    Bytes = Value->Bytes;
    return true;
}

bool FOrbitCallFrame::PutStruct(int32 Index, UScriptStruct* Type, bool bArray, const void* Source)
{
    TArray<uint8> Bytes;
    return FOrbitScriptBuffer::EncodeStruct(Type, bArray, Source, Bytes) && PutPayload(Index, Type, bArray, Bytes);
}

bool FOrbitCallFrame::GetStruct(int32 Index, UScriptStruct* Type, bool bArray, void* Target) const
{
    const auto* Value = FindStruct(Index, Type, bArray);
    return Value && Target && FOrbitScriptBuffer::DecodeStruct(Type, bArray, Value->Bytes, Target);
}

const FOrbitCallFrame::FContainerValue* FOrbitCallFrame::FindContainer(int32 Index, FName Type) const
{
    const auto* Value = Find<FContainerValue>(Index);
    return Value && !Type.IsNone() && (Value->Type.IsNone() || Value->Type == Type) ? Value : nullptr;
}

bool FOrbitCallFrame::PutContainerPayload(int32 Index, FName Type, const TArray<uint8>& Bytes)
{
    if (Type.IsNone() || Bytes.IsEmpty() || Bytes.Num() > MaxScriptElements ||
        (Find<FContainerValue>(Index) && !FindContainer(Index, Type)))
        return false;
    return Store(Index, FContainerValue{Type, Bytes});
}

bool FOrbitCallFrame::GetContainerPayload(int32 Index, const FProperty* Property, TArray<uint8>& Bytes) const
{
    const auto* Value = FindContainer(Index, FOrbitScriptBuffer::ContainerType(Property));
    if (!Value || !FOrbitScriptBuffer::DecodeContainer(Property, Value->Bytes, nullptr))
        return false;
    Bytes = Value->Bytes;
    return true;
}

bool FOrbitCallFrame::PutContainer(int32 Index, const FProperty* Property, const void* Source)
{
    TArray<uint8> Bytes;
    return FOrbitScriptBuffer::EncodeContainer(Property, Source, Bytes) &&
           PutContainerPayload(Index, FOrbitScriptBuffer::ContainerType(Property), Bytes);
}

bool FOrbitCallFrame::GetContainer(int32 Index, const FProperty* Property, void* Target) const
{
    const auto* Value = FindContainer(Index, FOrbitScriptBuffer::ContainerType(Property));
    return Value && Target && FOrbitScriptBuffer::DecodeContainer(Property, Value->Bytes, Target);
}

int32 FOrbitCallFrame::Transfer(int32 Index, int32 Kind, void* Data, int32 Count, bool bWrite)
{
    if (Error)
        return Error;
    if (static_cast<uint32>(Index) >= UE_ARRAY_COUNT(Slots) || !ValidBuffer(Data, Count))
        return -2;
    if (Kind == 36)
    {
        // A delegate holds a weak UE object and reflected name. Never persist a managed function pointer.
        constexpr int32 Header = 1 + sizeof(uint64);
        if (!IsInGameThread()) return -2;
        if (!bWrite)
        {
            FScriptDelegate Delegate;
            if (!Get(Index, Delegate)) return -2;
            if (!Delegate.IsBound()) return 0;
            UObject* Target = Delegate.GetUObject();
            if (!IsValid(Target) || Target->IsTemplate()) return -1;
            const UFunction* Handler = Target->FindFunction(Delegate.GetFunctionName());
            if (!Handler || !Handler->HasAllFunctionFlags(FUNC_Public | FUNC_BlueprintCallable) ||
                Handler->HasAnyFunctionFlags(FUNC_Static | FUNC_Net | FUNC_EditorOnly | FUNC_Delegate |
                    FUNC_MulticastDelegate | FUNC_UbergraphFunction | FUNC_BlueprintAuthorityOnly)) return -4;
            const FString Name = Handler->GetName();
            if (Name.IsEmpty() || Name.Len() >= NAME_SIZE) return -4;
            const int32 Length = Header + Name.Len() * sizeof(TCHAR);
            if (Count < Length) return Length;
            uint64 Key = 0;
            uint8* Bytes = static_cast<uint8*>(Data);
            if (auto* Actor = Cast<AActor>(Target))
            {
                Bytes[0] = 1;
                Key = OrbitNative::BorrowActor(Actor);
            }
            else if (auto* Part = Cast<UActorComponent>(Target))
            {
                Bytes[0] = 2;
                if (OrbitNative::TrackActorComponent(Part, &Key) != 0) return -3;
            }
            else
            {
                Bytes[0] = 3;
                if (OrbitNative::TrackObject(Target, &Key) != 0) return -3;
            }
            if (!Key) return -3;
            FMemory::Memcpy(Bytes + 1, &Key, sizeof(Key));
            FMemory::Memcpy(Bytes + Header, *Name, Length - Header);
            return Length;
        }
        if (Count <= Header || Count >= Header + NAME_SIZE * int32(sizeof(TCHAR)) ||
            (Count - Header) % sizeof(TCHAR) != 0) return -2;
        const uint8* Bytes = static_cast<const uint8*>(Data);
        uint64 Key;
        FMemory::Memcpy(&Key, Bytes + 1, sizeof(Key));
        UObject* Object = nullptr;
        switch (Bytes[0])
        {
        case 1: Object = OrbitNative::ResolveActor(Key); break;
        case 2: Object = OrbitNative::ResolveActorComponent(Key); break;
        case 3: Object = OrbitNative::ResolveTrackedObject(Key); break;
        default: return -4;
        }
        if (!IsValid(Object) || Object->IsTemplate()) return -1;
        TCHAR Name[NAME_SIZE];
        const int32 Length = (Count - Header) / sizeof(TCHAR);
        FMemory::Memcpy(Name, Bytes + Header, Count - Header);
        Name[Length] = 0;
        if (FCString::Strlen(Name) != Length) return -4;
        const FName Id(Length, Name, FNAME_Find);
        const UFunction* Handler = Id.IsNone() ? nullptr : Object->FindFunction(Id);
        if (!Handler || !Handler->HasAllFunctionFlags(FUNC_Public | FUNC_BlueprintCallable) ||
            Handler->HasAnyFunctionFlags(FUNC_Static | FUNC_Net | FUNC_EditorOnly | FUNC_Delegate |
                FUNC_MulticastDelegate | FUNC_UbergraphFunction | FUNC_BlueprintAuthorityOnly) ||
            !Handler->GetName().Equals(Name, OrbitNative::ReflectedNameCase)) return -4;
        FScriptDelegate Delegate;
        Delegate.BindUFunction(Object, Id);
        return Store(Index, Delegate) ? 0 : -2;
    }
    if (Kind == FOrbitScriptBuffer::InterfaceKind)
    {
        if (!bWrite)
        {
            const auto* Packet = Find<FInterfaceValue>(Index);
            return Packet ? CopyElements(Packet->Bytes, sizeof(Packet->Bytes), Data, Count) : -2;
        }
        FInterfaceValue Packet;
        if (Count != sizeof(Packet.Bytes)) return -2;
        FMemory::Memcpy(Packet.Bytes, Data, Count);
        return Store(Index, Packet) ? 0 : -2;
    }
    if (Kind == FOrbitScriptBuffer::ComponentKind || Kind == 31)
    {
        if (!bWrite)
        {
            const auto* Value = Find<FComponentValue>(Index);
            return Value ? CopyElements(&Value->Key, 1, Data, Count) : -2;
        }
        if (Count != 1)
            return -2;
        uint64 Key;
        FMemory::Memcpy(&Key, Data, sizeof(Key));
        if (Key && !(Kind == 31 ? OrbitNative::ResolveActorComponent(Key) : ResolveScriptComponent(Key)))
            return -1;
        return Store(Index, FComponentValue{Key}) ? 0 : -2;
    }
    FValue& Slot = Slots[Index];
    const bool bEmpty = Slot.IsType<FEmptyVariantState>();
    auto Buffer = [&]<typename T>() {
        if (bEmpty ? !bWrite : !Slot.IsType<T>())
            return -2;
        if (bEmpty)
            Slot.Emplace<T>();
        const int32 Result = FOrbitScriptBuffer::Transfer(Slot.Get<T>(), Kind, Data, Count, bWrite);
        if (bEmpty && Result < 0)
            Slot.Emplace<FEmptyVariantState>();
        return Result;
    };
    if (Kind == FOrbitScriptBuffer::NameKind)
        return Buffer.operator()<FName>();
    if (Kind == FOrbitScriptBuffer::TextKind)
        return Buffer.operator()<FText>();
    if (Kind == FOrbitScriptBuffer::DoubleKind)
        return Buffer.operator()<double>();
    if (Kind == FOrbitSoftType::ObjectKind || Kind == FOrbitSoftType::ClassKind)
    {
        const auto* Previous = Slot.TryGet<FSoftValue>();
        if (Previous ? Previous->Kind != Kind : (!bWrite || !bEmpty))
            return -2;
        if (Previous && Previous->Base.IsStale())
            return -1;
        UClass* Base = Previous ? Previous->Base.Get() : nullptr;
        const FOrbitSoftType Type{Base ? Base : UObject::StaticClass(), static_cast<uint8>(Kind)};
        FString Path = bWrite ? FString() : Previous->Path;
        const int32 Result = Type.Transfer(Path, Kind, Data, Count, bWrite);
        if (bWrite && Result == 0)
            Slot.Set<FSoftValue>(FSoftValue{Base, Type.Kind, MoveTemp(Path)});
        return Result;
    }
    if (Kind == FOrbitScriptBuffer::ClassKind)
    {
        const auto* Previous = Slot.TryGet<FClassValue>();
        if (!Previous && (!bWrite || !bEmpty))
            return -2;
        if (Previous && (Previous->Base.IsStale() || Previous->Value.IsStale()))
            return -1;
        // A managed input or return has no native declaration yet. GetClassValue
        // enforces the eventual signature before the caller can observe the value.
        UClass* Base = Previous ? Previous->Base.Get() : nullptr;
        UClass* Value = Previous ? Previous->Value.Get() : nullptr;
        const int32 Result = FOrbitScriptBuffer::TransferClass(Base ? Base : UObject::StaticClass(), Value,
                                                                Kind, Data, Count, bWrite);
        if (bWrite && Result == 0)
            Slot.Set<FClassValue>(FClassValue{Base, Value});
        return Result;
    }
    if (Kind < 1 || Kind > 14)
        return -2;
    if (Kind == 14)
    {
        const auto* Previous = Slot.TryGet<FContainerValue>();
        if (!bEmpty && !Previous)
            return -2;
        if (!bWrite)
            return Previous ? CopyElements(Previous->Bytes.GetData(), Previous->Bytes.Num(), Data, Count) : -2;
        if (Count < int32(sizeof(int32)))
            return -4;
        FContainerValue Value{Previous ? Previous->Type : NAME_None, {}};
        Value.Bytes.Append(static_cast<const uint8*>(Data), Count);
        Slot.Set<FContainerValue>(MoveTemp(Value));
        return 0;
    }
    if (Kind == 10 || Kind == 11)
    {
        const bool bArray = Kind == 11;
        auto* Previous = Slot.TryGet<FStructValue>();
        if (!bEmpty && (!Previous || Previous->bArray != bArray))
            return -2;
        if (!bWrite)
            return Previous ? CopyElements(Previous->Bytes.GetData(), Previous->Bytes.Num(), Data, Count) : -2;
        if (!Count)
            return -4;
        // Managed inputs acquire their reflected type when GetStruct resolves the actual signature.
        FStructValue Value{Previous ? Previous->Type : nullptr, bArray, {}};
        Value.Bytes.Append(static_cast<const uint8*>(Data), Count);
        Slot.Set<FStructValue>(MoveTemp(Value));
        return 0;
    }
    if (bEmpty ? !bWrite : Slot.GetIndex() != static_cast<SIZE_T>(Kind >= 12 ? Kind - 1 : Kind))
        return -2;

    if (Kind == 1)
        return Buffer.operator()<FString>();
    if (Kind == 2)
        return Buffer.operator()<FVector>();
    if (Kind == 3)
        return Buffer.operator()<TArray<int32>>();
    if (Kind == 12)
        return Buffer.operator()<TMap<int32, int32>>();
    if (Kind == 13)
        return Buffer.operator()<TSet<int32>>();

    if (bWrite && Count != 1)
        return -2;
    if (Kind == 9)
    {
        uint64 Key;
        if (bWrite)
            FMemory::Memcpy(&Key, Data, sizeof(Key));
        else
            Key = Slot.Get<FObjectValue>().Key;
        if (Key && !OrbitNative::ResolveTrackedObject(Key))
            return -1;
        if (!bWrite)
            return CopyElements(&Key, 1, Data, Count);
        Slot.Set<FObjectValue>(FObjectValue{Key});
        return 0;
    }
    if (Kind == 4)
    {
        uint64 Key;
        if (bWrite)
            FMemory::Memcpy(&Key, Data, sizeof(Key));
        else
            Key = Slot.Get<uint64>();
        if (Key && !OrbitNative::ResolveActor(Key))
            return -1;
        if (!bWrite)
            return CopyElements(&Key, 1, Data, Count);
        Slot.Set<uint64>(Key);
        return 0;
    }
    if (Kind == 5)
    {
        if (!bWrite)
            return CopyElements(&Slot.Get<FEnumValue>().Byte, 1, Data, Count);
        const uint8 Byte = *static_cast<uint8*>(Data);
        // A managed input first acquires its specific enum type at the generated native Get<T> site.
        const UEnum* Type = bEmpty ? nullptr : Slot.Get<FEnumValue>().Type;
        if (Byte == MAX_uint8 || (Type && !ValidScriptEnum(Type, Byte)))
            return -4;
        Slot.Set<FEnumValue>(FEnumValue{Type, Byte});
        return 0;
    }
    if (Kind == 8)
    {
        if (!bWrite)
        {
            const uint8 Byte = Slot.Get<bool>() ? 1 : 0;
            return CopyElements(&Byte, 1, Data, Count);
        }
        const uint8 Byte = *static_cast<uint8*>(Data);
        if (Byte > 1)
            return -4;
        Slot.Set<bool>(Byte != 0);
        return 0;
    }
    if (Kind == 6)
    {
        if (!bWrite)
            return CopyElements(&Slot.Get<int32>(), 1, Data, Count);
        int32 Value;
        FMemory::Memcpy(&Value, Data, sizeof(Value));
        Slot.Set<int32>(Value);
        return 0;
    }
    if (!bWrite)
        return CopyElements(&Slot.Get<float>(), 1, Data, Count);
    float Value;
    FMemory::Memcpy(&Value, Data, sizeof(Value));
    return Put(Index, Value) ? 0 : -4;
}
