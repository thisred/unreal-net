#include "OrbitBridge.h"
#include "Blueprint/WidgetTree.h"
#include "Camera/CameraComponent.h"
#include "Components/ActorComponent.h"
#include "Components/BoxComponent.h"
#include "Components/Button.h"
#include "Components/ChildActorComponent.h"
#include "Components/MeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/ProgressBar.h"
#include "Components/SceneComponent.h"
#include "Components/ShapeComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextBlock.h"
#include "Engine/HitResult.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Modules/ModuleManager.h"
#include "OrbitActors.h"
#include "OrbitAudio.h"
#include "OrbitAutomation.h"
#include "OrbitClick.h"
#include "OrbitHost.h"
#include "OrbitHUD.h"
#include "OrbitInput.h"
#include "OrbitMapping.h"
#include "OrbitPlayers.h"
#include "OrbitQueries.h"
#include "OrbitReflectedCall.h"
#include "OrbitScriptComponent.h"
#include "OrbitScriptTypes.h"
#include "OrbitTravel.h"
#include "OrbitWorldArrays.h"
#include "OrbitWorldSubsystem.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/PhysicsHandleComponent.h"
#include "UObject/GarbageCollection.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, OrbitBridge)

namespace OrbitNative
{
static_assert(sizeof(TCHAR) == 2 && sizeof(FOrbitFunction) == 8);
static FOrbitEntry Entry = nullptr;
static uint32 Generation = 0;

// Mounts and panel ids share the monotonically increasing generation. Keep each
// session at a stable address across nested world creation or teardown.
struct FBridgeSession
{
    uint32 Id = 0;
    TWeakObjectPtr<UWorld> World;
    FDelegateHandle AsyncTick;
    uint32 Panel = 0;
    bool bUnmounting = false;
    bool bDispatching = false;
    TArray<TWeakObjectPtr<UWidget>> Controls;
    TMap<uint64, TStrongObjectPtr<UOrbitClick>> Routes;
    FString Failure;
    int32 LastCode = 0;
};

using FSessionPtr = TSharedPtr<FBridgeSession, ESPMode::NotThreadSafe>;
static TMap<uint32, FSessionPtr> BridgeSessions;

static FSessionPtr SessionForWorld(const UWorld* World)
{
    for (const auto& Pair : BridgeSessions)
        if (World ? Pair.Value->World.Get() == World : BridgeSessions.Num() == 1)
            return Pair.Value;
    return {};
}

static FSessionPtr SessionForPanel(uint32 Id)
{
    if (Id)
        for (const auto& Pair : BridgeSessions)
            if (Pair.Value->Panel == Id)
                return Pair.Value;
    return {};
}

template <typename T> T* Resolve(uint64 Key)
{
    if (!IsInGameThread())
        return nullptr;
    const uint32 Panel = static_cast<uint32>(Key >> 32);
    const uint32 Mount = FOrbitMountScope::Current();
    const auto State = Mount ? BridgeSessions.FindRef(Mount) : SessionForPanel(Panel);
    const int32 Slot = static_cast<int32>(Key & 0xFFFFFFFFu);
    if (!State || !Panel || Panel != State->Panel || !State->Controls.IsValidIndex(Slot))
        return nullptr;
    return Cast<T>(State->Controls[Slot].Get());
}

template <typename T> bool Register(UWidgetTree* Tree, const TCHAR* Name, int32 Slot, FString& Error)
{
    auto& Controls = BridgeSessions.FindChecked(FOrbitMountScope::Current())->Controls;
    T* Widget = Tree->FindWidget<T>(FName(Name));
    if (!Widget || Controls.Num() != Slot)
    {
        Error = FString::Printf(TEXT("Missing or invalid %s (%s)"), Name, *T::StaticClass()->GetName());
        return false;
    }
    Controls.Add(Widget);
    return true;
}

FLinearColor FromRgb(uint32 Rgb)
{
    return FLinearColor::FromSRGBColor(FColor((Rgb >> 16) & 255, (Rgb >> 8) & 255, Rgb & 255));
}

static int32 CopyString(const FString& Value, TCHAR* Out, int32 Capacity)
{
    if (Value.Len() <= Capacity && !Value.IsEmpty())
    {
        FMemory::Memcpy(Out, *Value, Value.Len() * sizeof(TCHAR));
    }
    return Value.Len();
}

int32 CopyText(const FText& Text, TCHAR* Out, int32 Capacity)
{
    return CopyString(Text.ToString(), Out, Capacity);
}

static int32 CDECL GetObjectPath(uint64 Key, TCHAR* Out, int32 Capacity)
{
    const UObject* Object = ResolveTrackedObject(Key);
    return Object ? CopyString(Object->GetPathName(), Out, Capacity) : -1;
}

static int32 CDECL GetObjectClassPath(uint64 Key, TCHAR* Out, int32 Capacity)
{
    const UObject* Object = ResolveTrackedObject(Key);
    return Object ? CopyString(Object->GetClass()->GetPathName(), Out, Capacity) : -1;
}

static int32 CDECL GetActorClassPath(uint64 Key, TCHAR* Out, int32 Capacity)
{
    const AActor* Actor = ResolveActor(Key);
    if (!Actor)
        return -1;
    return CopyString(Actor->GetClass()->GetPathName(), Out, Capacity);
}

template <typename T> void SetRoute(UButton* Button, T& Event, int32 Slot, int32 Signal, bool Enable)
{
    const auto State = BridgeSessions.FindChecked(FOrbitMountScope::Current());
    auto& Routes = State->Routes;
    const uint64 Key = (static_cast<uint64>(Slot) << 32) | static_cast<uint32>(Signal);
    if (Enable)
    {
        UOrbitClick* Receiver = NewObject<UOrbitClick>(Button);
        Receiver->Id = State->Panel;
        Receiver->Slot = Slot;
        Receiver->Signal = Signal;
        Routes.Add(Key, TStrongObjectPtr<UOrbitClick>(Receiver));
        Event.AddUniqueDynamic(Receiver, &UOrbitClick::Invoke);
    }
    else if (auto* Receiver = Routes.Find(Key))
    {
        Event.RemoveDynamic(Receiver->Get(), &UOrbitClick::Invoke);
        Routes.Remove(Key);
    }
}

static int32 CDECL ReadWorldClock(uint32 Mount, uint64* Frame, double* Seconds)
{
    UWorld* World = ResolveWorld(Mount);
    if (!Frame || !Seconds || !World)
        return -1;
    *Frame = GFrameCounter;
    *Seconds = World->GetTimeSeconds();
    return 0;
}

static int32 CDECL SetOverlapSink(uint64 Key, FOrbitOverlapSink Sink)
{
    UPrimitiveComponent* Source = ResolvePrimitiveComponent(Key);
    UWorld* World = Source ? Source->GetWorld() : nullptr;
    UOrbitWorldSubsystem* System = World ? World->GetSubsystem<UOrbitWorldSubsystem>() : nullptr;
    if (!System)
        return -1;
    System->ObserveOverlaps(Source, Sink);
    return 0;
}

} // namespace OrbitNative

#include "OrbitGenerated.inl"

namespace OrbitNative
{
static void WireButtons(FBridgeSession& State, bool Enable)
{
    for (int32 Slot = 0; Slot < State.Controls.Num(); ++Slot)
        if (UButton* Button = Cast<UButton>(State.Controls[Slot].Get()))
            Wire(Button, Slot, Enable);
}

static bool Dispatch(FBridgeSession& State, int32 Operation, int32 Slot)
{
    if (!Entry || !State.Id || State.bDispatching)
        return false;
    FOrbitMountScope Scope(State.Id);
    TGuardValue<bool> Guard(State.bDispatching, true);
    TCHAR Message[512] = {};
    int32 Result = Entry(Operation, State.Id, Slot, OrbitSchema, Functions, UE_ARRAY_COUNT(Functions), Message,
                         UE_ARRAY_COUNT(Message));
    // A failed world callback should be reported without disabling unrelated UMG click handlers.
    if (Result != 0 && Operation == -5)
    {
        UE_LOG(LogTemp, Error, TEXT("Orbit async tick failed in world %u: %s"), State.Id, Message);
    }
    else if (Result != 0)
    {
        State.LastCode = Result;
        State.Failure = Message;
    }
    return Result == 0;
}

static void FinishStop(uint32 Id)
{
    const auto State = BridgeSessions.FindRef(Id);
    if (!State)
        return;
    FOrbitMountScope Scope(Id);
    FOrbitBridge::Unmount(State->Panel);
    // Managed cancellation must run while native streamable handles still belong to this mount.
    Dispatch(*State, -6, 0);
    ClearInputActions(Id);
    ClearInputMappings(Id);
    const int32 Remaining = PendingAssetCount(Id);
    UnmountActors(Id);
    Dispatch(*State, 1, Remaining);
    BridgeSessions.Remove(Id);
}

bool FOrbitMountScope::DeferStop(uint32 Id)
{
    // A callback can end its own session or an outer one. Wait for that world's
    // outermost call to return before asking the host to cancel and unload it.
    FOrbitMountScope* Last = nullptr;
    for (auto* Scope = Top; Scope; Scope = Scope->Previous)
        if (Scope->Mount == Id)
            Last = Scope;
    if (!Last)
        return false;
    Last->bStopAtExit = true;
    return true;
}

FOrbitMountScope::~FOrbitMountScope()
{
    Top = Previous;
    if (bStopAtExit)
        FinishStop(Mount);
}
} // namespace OrbitNative

void UOrbitClick::Invoke()
{
    if (!IsInGameThread())
        return;
    const auto State = OrbitNative::SessionForPanel(Id);
    if (State && State->LastCode == 0 && !State->bUnmounting)
        OrbitNative::Dispatch(*State, 2 + Signal, Slot);
}

void UOrbitWorldSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
    Super::OnWorldBeginPlay(InWorld);
    using namespace OrbitNative;
    if (Session || !InWorld.IsGameWorld())
        return;
    if (Generation == MAX_uint32 || SessionForWorld(&InWorld))
    {
        UE_LOG(LogTemp, Error, TEXT("Cannot allocate an Orbit session for %s."), *InWorld.GetName());
        return;
    }
    auto State = MakeShared<FBridgeSession, ESPMode::NotThreadSafe>();
    if (!Entry)
        Entry = LoadOrbitHost(State->Failure);
    if (!Entry || !MountActors(&InWorld, Generation + 1))
    {
        UE_LOG(LogTemp, Error, TEXT("Could not start Orbit world: %s"), *State->Failure);
        return;
    }
    State->World = &InWorld;
    Session = State->Id = ++Generation;
    BridgeSessions.Add(Session, State);
    if (!Dispatch(*State, -1, 0))
    {
        UE_LOG(LogTemp, Error, TEXT("Managed world startup failed: %s"), *State->Failure);
        Stop();
        return;
    }
    if (!Session)
        return;
    State->AsyncTick = FWorldDelegates::OnWorldTickEnd.AddLambda(
        [Id = Session, LastGC = GetLastGCTime()](UWorld* World, ELevelTick, float) mutable
    {
        const auto TickState = OrbitNative::BridgeSessions.FindRef(Id);
        if (TickState && World == TickState->World.Get() && !World->bIsTearingDown && !TickState->bDispatching)
        {
            // Signal collection on the existing game-thread tick, never enter managed code inside GC.
            const double CurrentGC = GetLastGCTime();
            const bool bCollected = CurrentGC != LastGC;
            LastGC = CurrentGC;
            OrbitNative::Dispatch(*TickState, -5, bCollected ? 1 : 0);
        }
    });
}

void UOrbitWorldSubsystem::OnWorldEndPlay(UWorld& InWorld)
{
    Stop();
    Super::OnWorldEndPlay(InWorld);
}

void UOrbitWorldSubsystem::Deinitialize()
{
    Stop();
    Super::Deinitialize();
}

void UOrbitWorldSubsystem::Stop()
{
    using namespace OrbitNative;
    if (!Session)
        return;
    const auto State = BridgeSessions.FindRef(Session);
    Session = 0;
    OverlapSink = nullptr;
    if (!State)
        return;
    FWorldDelegates::OnWorldTickEnd.Remove(State->AsyncTick);
    State->AsyncTick.Reset();
    if (!FOrbitMountScope::DeferStop(State->Id))
        FinishStop(State->Id);
}

bool FOrbitBridge::HasPanel()
{
    using namespace OrbitNative;
    if (IsInGameThread())
        for (const auto& Pair : BridgeSessions)
            if (Pair.Value->Panel && FOrbitMountScope::Allows(Pair.Key))
                return true;
    return false;
}

bool FOrbitBridge::ReloadWorld(int32 Version, FString& Error, UWorld* ExpectedWorld)
{
    using namespace OrbitNative;
    if (!IsInGameThread())
        return false;
    const auto State = SessionForWorld(ExpectedWorld);
    if (!State || FOrbitMountScope::Current() || State->bDispatching || State->bUnmounting || (Version != 1 && Version != 2) ||
        !State->World.IsValid() || State->World->bIsTearingDown)
    {
        Error = !ExpectedWorld && BridgeSessions.Num() > 1
                    ? TEXT("Specify the Orbit world to reload when several worlds are running.")
                    : TEXT("No idle Orbit world or invalid version.");
        return false;
    }
    if (Dispatch(*State, -4, Version))
        return true;
    Error = State->Failure;
    State->LastCode = 0;
    State->Failure.Reset();
    return false;
}

#if WITH_EDITOR
int32 FOrbitBridge::UpdateMethods(UWorld* World, bool bPoll, FString& Error)
{
    using namespace OrbitNative;
    if (!IsInGameThread() || !Entry || !IsValid(World))
        return -1;
    const auto State = SessionForWorld(World);
    if (BridgeSessions.Num() != 1 || !State || FOrbitMountScope::Current() || State->bDispatching ||
        State->bUnmounting || World->bIsTearingDown)
    {
        Error = BridgeSessions.Num() > 1 ? TEXT("Method updates require a single live Orbit world.")
                                         : TEXT("No matching idle Orbit world.");
        return -1;
    }
    // Compiler status and diagnostics belong to this editor request, never to the UMG LastCode.
    FOrbitMountScope Scope(State->Id);
    TGuardValue<bool> Guard(State->bDispatching, true);
    TCHAR Message[2048] = {};
    const int32 Status = Entry(-7, State->Id, bPoll ? 1 : 0, OrbitSchema, Functions, UE_ARRAY_COUNT(Functions),
                               Message, UE_ARRAY_COUNT(Message));
    if (Status < 0 || Status == 3)
        Error = Message[0] ? Message : TEXT("The managed host rejected the method update. Run prepare again.");
    return Status;
}
#endif

uint32 FOrbitBridge::Mount(UWidgetTree* Tree, FString& Error)
{
    using namespace OrbitNative;
    UWorld* World = IsInGameThread() && IsValid(Tree) ? Tree->GetWorld() : nullptr;
    const auto State = World ? SessionForWorld(World) : FSessionPtr();
    if (!State || State->Panel || State->bDispatching || State->bUnmounting || World->bIsTearingDown ||
        Generation == MAX_uint32)
    {
        Error = TEXT("Expected a live Orbit world with no active panel.");
        return 0;
    }
    FOrbitMountScope Scope(State->Id);
    if (!RegisterWidgets(Tree, Error))
    {
        State->Controls.Reset();
        return 0;
    }
    State->Panel = ++Generation;
    State->LastCode = 0;
    State->Failure.Reset();
    if (!Dispatch(*State, -2, static_cast<int32>(State->Panel)))
    {
        Error = State->Failure;
        State->Controls.Reset();
        State->Panel = 0;
        return 0;
    }
    WireButtons(*State, true);
    return State->Panel;
}

void FOrbitBridge::Unmount(uint32 Id)
{
    using namespace OrbitNative;
    if (!IsInGameThread())
        return;
    const auto State = SessionForPanel(Id);
    if (!State || State->bUnmounting)
        return;
    FOrbitMountScope Scope(State->Id);
    TGuardValue<bool> Guard(State->bUnmounting, true);
    WireButtons(*State, false);
    State->Routes.Reset();
    Dispatch(*State, -3, static_cast<int32>(Id));
    State->Controls.Reset();
    State->Panel = 0;
}

int32 FOrbitBridge::Result(uint32 Id, FString& Error)
{
    const auto State = IsInGameThread() ? OrbitNative::SessionForPanel(Id) : OrbitNative::FSessionPtr();
    if (!State)
    {
        Error = TEXT("Panel expired.");
        return -1;
    }
    Error = State->Failure;
    return State->LastCode;
}
