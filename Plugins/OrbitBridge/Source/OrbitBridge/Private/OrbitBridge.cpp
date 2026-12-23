#include "OrbitBridge.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/ProgressBar.h"
#include "Components/SceneComponent.h"
#include "Components/TextBlock.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Modules/ModuleManager.h"
#include "OrbitActors.h"
#include "OrbitClick.h"
#include "OrbitHost.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, OrbitBridge)

namespace OrbitNative
{
static_assert(sizeof(TCHAR) == 2 && sizeof(FOrbitFunction) == 8);
static FOrbitEntry Entry = nullptr;
static uint32 Generation = 0;
static uint32 Active = 0;
static bool Unmounting = false;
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

#include "OrbitGenerated.inl"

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

static void Dispatch(int32 Operation, int32 Slot)
{
    TCHAR Message[512] = {};
    int32 Result = Entry(Operation, Active, Slot, OrbitSchema, Functions, UE_ARRAY_COUNT(Functions), Message,
                         UE_ARRAY_COUNT(Message));
    if (Result != 0)
    {
        LastCode = Result;
        Failure = Message;
    }
}
} // namespace OrbitNative

void UOrbitClick::Invoke()
{
    if (IsInGameThread() && Id && Id == OrbitNative::Active && OrbitNative::LastCode == 0)
    {
        OrbitNative::Dispatch(2 + Signal, Slot);
    }
}

uint32 FOrbitBridge::Mount(UWidgetTree* Tree, FString& Error)
{
    using namespace OrbitNative;
    if (!IsInGameThread() || !Tree || Active)
    {
        Error = TEXT("Only one active panel on the game thread is supported.");
        return 0;
    }
    if (!Entry)
    {
        Entry = LoadOrbitHost(Error);
        if (!Entry)
            return 0;
    }
    if (!RegisterWidgets(Tree, Error))
    {
        Controls.Reset();
        return 0;
    }
    if (Generation == MAX_uint32 || !MountActors(Tree->GetWorld(), Generation + 1))
    {
        Controls.Reset();
        Error = TEXT("Orbit requires a live game world and a fresh mount id.");
        return 0;
    }
    Active = ++Generation;
    LastCode = 0;
    Failure.Reset();
    Dispatch(0, -1);
    if (LastCode != 0)
    {
        Error = Failure;
        Unmount(Active);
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
    UnmountActors();
    Dispatch(1, -1);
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
