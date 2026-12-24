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
static uint32 WorldId = 0;
static TWeakObjectPtr<UWorld> BoundWorld;
static FDelegateHandle AsyncTick;
static uint32 Active = 0;
static bool Unmounting = false;
static bool Dispatching = false;
static TArray<TWeakObjectPtr<UWidget>> Controls;
static TMap<uint64, TStrongObjectPtr<UOrbitClick>> Routes;
static FString Failure;
static int32 LastCode = 0;

template <typename T> T* Resolve(uint64 Key)
{
    const int32 Slot = static_cast<int32>(Key & 0xFFFFFFFFu);
    if (!IsInGameThread() || !Active || (Key >> 32) != Active || !Controls.IsValidIndex(Slot))
    {
        return nullptr;
    }
    return Cast<T>(Controls[Slot].Get());
}

template <typename T> bool Register(UWidgetTree* Tree, const TCHAR* Name, int32 Slot, FString& Error)
{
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
    const uint64 Key = (static_cast<uint64>(Slot) << 32) | static_cast<uint32>(Signal);
    if (Enable)
    {
        UOrbitClick* Receiver = NewObject<UOrbitClick>(Button);
        Receiver->Id = Active;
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
    if (!IsInGameThread() || !Frame || !Seconds || !Mount || WorldId != Mount)
        return -1;
    UWorld* World = BoundWorld.Get();
    if (!World || World->bIsTearingDown)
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
static void WireButtons(bool Enable)
{
    for (int32 Slot = 0; Slot < Controls.Num(); ++Slot)
    {
        if (UButton* Button = Cast<UButton>(Controls[Slot].Get()))
        {
            Wire(Button, Slot, Enable);
        }
    }
}

static bool Dispatch(int32 Operation, int32 Slot)
{
    if (!Entry || !WorldId || Dispatching)
        return false;
    TGuardValue<bool> Guard(Dispatching, true);
    TCHAR Message[512] = {};
    int32 Result = Entry(Operation, WorldId, Slot, OrbitSchema, Functions, UE_ARRAY_COUNT(Functions), Message,
                         UE_ARRAY_COUNT(Message));
    // A failed world callback should be reported without disabling unrelated UMG click handlers.
    if (Result != 0 && Operation == -5)
    {
        UE_LOG(LogTemp, Error, TEXT("Orbit async tick failed: %s"), Message);
    }
    else if (Result != 0)
    {
        LastCode = Result;
        Failure = Message;
    }
    return Result == 0;
}
} // namespace OrbitNative

void UOrbitClick::Invoke()
{
    if (IsInGameThread() && Id && Id == OrbitNative::Active && OrbitNative::LastCode == 0)
    {
        OrbitNative::Dispatch(2 + Signal, Slot);
    }
}

void UOrbitWorldSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
    Super::OnWorldBeginPlay(InWorld);
    using namespace OrbitNative;
    if (Session || !InWorld.IsGameWorld())
        return;
    if (WorldId || Generation == MAX_uint32)
    {
        UE_LOG(LogTemp, Error, TEXT("Orbit supports one live game world per process."));
        return;
    }
    Failure.Reset();
    LastCode = 0;
    if (!Entry)
        Entry = LoadOrbitHost(Failure);
    if (!Entry || !MountActors(&InWorld, Generation + 1))
    {
        UE_LOG(LogTemp, Error, TEXT("Could not start Orbit world: %s"), *Failure);
        return;
    }
    BoundWorld = &InWorld;
    Session = WorldId = ++Generation;
    if (!Dispatch(-1, 0))
    {
        UE_LOG(LogTemp, Error, TEXT("Managed world startup failed: %s"), *Failure);
        Stop();
        return;
    }
    AsyncTick = FWorldDelegates::OnWorldTickEnd.AddLambda([LastGC = GetLastGCTime()](UWorld* World, ELevelTick, float) mutable
    {
        if (World == OrbitNative::BoundWorld.Get() && !World->bIsTearingDown && !OrbitNative::Dispatching)
        {
            // Signal collection on the existing game-thread tick, never enter managed code inside GC.
            const double CurrentGC = GetLastGCTime();
            OrbitNative::Dispatch(-5, CurrentGC != LastGC ? 1 : 0);
            LastGC = CurrentGC;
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
    if (!Session || Session != WorldId)
        return;
    Session = 0;
    OverlapSink = nullptr;
    FWorldDelegates::OnWorldTickEnd.Remove(AsyncTick);
    AsyncTick.Reset();
    FOrbitBridge::Unmount(Active);
    // Managed cancellation must run while native streamable handles still belong to this mount.
    Dispatch(-6, 0);
    ClearInputActions();
    ClearInputMappings();
    const int32 Remaining = PendingAssetCount();
    UnmountActors();
    Dispatch(1, Remaining);
    BoundWorld.Reset();
    WorldId = 0;
}

bool FOrbitBridge::HasPanel()
{
    return OrbitNative::Active != 0;
}

bool FOrbitBridge::ReloadWorld(int32 Version, FString& Error, UWorld* ExpectedWorld)
{
    using namespace OrbitNative;
    if (!IsInGameThread() || !WorldId || Dispatching || Unmounting || (Version != 1 && Version != 2) ||
        (ExpectedWorld && (ExpectedWorld != BoundWorld.Get() || ExpectedWorld->bIsTearingDown)))
    {
        Error = TEXT("No idle Orbit world or invalid version.");
        return false;
    }
    if (Dispatch(-4, Version))
        return true;
    Error = Failure;
    LastCode = 0;
    Failure.Reset();
    return false;
}

#if WITH_EDITOR
int32 FOrbitBridge::UpdateMethods(UWorld* World, bool bPoll, FString& Error)
{
    using namespace OrbitNative;
    if (!IsInGameThread() || !Entry || !WorldId || Dispatching || Unmounting || !IsValid(World) ||
        World != BoundWorld.Get() || World->bIsTearingDown)
    {
        Error = TEXT("No matching idle Orbit world.");
        return -1;
    }
    // Compiler status and diagnostics belong to this editor request, never to the UMG LastCode.
    TGuardValue<bool> Guard(Dispatching, true);
    TCHAR Message[2048] = {};
    const int32 Status = Entry(-7, WorldId, bPoll ? 1 : 0, OrbitSchema, Functions, UE_ARRAY_COUNT(Functions),
                               Message, UE_ARRAY_COUNT(Message));
    if (Status < 0 || Status == 3)
        Error = Message[0] ? Message : TEXT("The managed host rejected the method update. Run prepare again.");
    return Status;
}
#endif

uint32 FOrbitBridge::Mount(UWidgetTree* Tree, FString& Error)
{
    using namespace OrbitNative;
    if (!IsInGameThread() || !Tree || Active || !WorldId || Dispatching || Tree->GetWorld() != BoundWorld.Get() ||
        Generation == MAX_uint32)
    {
        Error = Failure.IsEmpty() ? TEXT("Expected a live Orbit world with no active panel.") : Failure;
        return 0;
    }
    if (!RegisterWidgets(Tree, Error))
    {
        Controls.Reset();
        return 0;
    }
    Active = ++Generation;
    LastCode = 0;
    Failure.Reset();
    if (!Dispatch(-2, static_cast<int32>(Active)))
    {
        Error = Failure;
        Controls.Reset();
        Active = 0;
        return 0;
    }
    WireButtons(true);
    return Active;
}

void FOrbitBridge::Unmount(uint32 Id)
{
    using namespace OrbitNative;
    if (!IsInGameThread() || !Id || Id != Active || Unmounting)
        return;
    TGuardValue<bool> Guard(Unmounting, true);
    WireButtons(false);
    Routes.Reset();
    Dispatch(-3, static_cast<int32>(Id));
    Controls.Reset();
    Active = 0;
}

int32 FOrbitBridge::Result(uint32 Id, FString& Error)
{
    if (!Id || Id != OrbitNative::Active)
    {
        Error = TEXT("Panel expired.");
        return -1;
    }
    Error = OrbitNative::Failure;
    return OrbitNative::LastCode;
}
