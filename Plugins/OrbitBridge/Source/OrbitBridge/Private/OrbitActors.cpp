#include "OrbitActors.h"

#include "Blueprint/UserWidget.h"
#include "Camera/CameraComponent.h"
#include "Components/ActorComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Components/Widget.h"
#include "Engine/AssetManager.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/CollisionProfile.h"
#include "Engine/DataAsset.h"
#include "Engine/DataTable.h"
#include "Engine/GameInstance.h"
#include "Engine/Level.h"
#include "Engine/LocalPlayer.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/TargetPoint.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/PackageName.h"
#include "OrbitBlueprintComponent.h"
#include "OrbitBlueprintObject.h"
#include "OrbitBridge.h"
#include "OrbitManagedActor.h"
#include "OrbitManagedObject.h"
#include "OrbitAsync.h"
#include "Engine/LatentActionManager.h"
#include "UObject/StrongObjectPtr.h"
#include "OrbitScriptComponent.h"
#include "OrbitScriptTypes.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Sound/SoundBase.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "Subsystems/Subsystem.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

UClass* FOrbitBridge::FindNativeReferenceClass(const FString& ManagedType)
{
#if defined(ORBIT_HAS_MANAGED_REFERENCE_CLASSES)
    return OrbitFindManagedReferenceClass(ManagedType);
#else
    // Bootstrap and older generated headers do not expose a reference registry.
    return nullptr;
#endif
}

#if WITH_EDITOR
FOrbitBridge::FEditorActorResolver& FOrbitBridge::EditorActorResolver()
{
    static FEditorActorResolver Resolver;
    return Resolver;
}

FOrbitBridge::FEditorActorPreview& FOrbitBridge::EditorActorPreview()
{
    static FEditorActorPreview Preview;
    return Preview;
}

FOrbitBridge::FEditorPlayerDefaults& FOrbitBridge::EditorPlayerDefaults()
{
    static FEditorPlayerDefaults Resolver;
    return Resolver;
}

FOrbitBridge::FEditorComponentResolver& FOrbitBridge::EditorComponentResolver()
{
    static FEditorComponentResolver Resolver;
    return Resolver;
}

FOrbitBridge::FEditorObjectResolver& FOrbitBridge::EditorObjectResolver()
{
    static FEditorObjectResolver Resolver;
    return Resolver;
}
#endif

namespace OrbitNative
{
static_assert(sizeof(FOrbitVector) == 24);

namespace
{
struct FTrackedActor
{
    TWeakObjectPtr<AActor> Actor;
    TMap<FObjectKey, uint64> Components;
    bool bOwned;
    int32 NextComponentSweep = 16;
};

struct FTrackedComponent
{
    TWeakObjectPtr<UActorComponent> Component;
    uint64 ActorKey;
    bool bRuntime = false;
};

struct FAssetLoad
{
    TSharedPtr<FStreamableHandle> Handle;
    UClass* AssetClass = nullptr;
    TStrongObjectPtr<UOrbitAsyncAsset> Node;

    void Release() const
    {
        if (Node.IsValid())
        {
            Node->Cancel();
            return;
        }
        if (!Handle || !Handle->IsActive())
            return;
        if (Handle->HasLoadCompleted())
            Handle->ReleaseHandle();
        else
            Handle->CancelHandle();
    }
};

// All world object types share one sequence. The lower half of the slot range belongs to widgets.
constexpr uint32 WorldBit = 0x80000000u;
struct FActorSession
{
    uint32 ActorMount = 0;
    FOrbitScriptSink ScriptSink = nullptr;
    uint32 LastWorldSlot = WorldBit;
    TWeakObjectPtr<UWorld> ActorWorld;
    TMap<uint64, FTrackedActor> Actors;
    TMap<FObjectKey, uint64> ActorKeys;
    TMap<uint64, FTrackedComponent> TrackedComponents;
    TMap<uint64, FAssetLoad> AssetLoads;
    TMap<uint64, TStrongObjectPtr<UOrbitLatentCallback>> LatentTargets;
    TMap<uint64, FObjectKey> TrackedObjects;
    TMap<FObjectKey, uint64> ObjectKeys;
    int32 NextObjectSweep = 64;
    TMap<uint64, TStrongObjectPtr<UClass>> ActorClasses;
    TMap<FString, uint64> ClassKeys;
    FDelegateHandle DestroyedHandler;

    uint64 IssueWorldKey()
    {
        if (LastWorldSlot == MAX_uint32)
            return 0;
        return (static_cast<uint64>(ActorMount) << 32) | ++LastWorldSlot;
    }

    void ForgetActor(AActor* Actor)
    {
        uint64 Key;
        if (!ActorKeys.IsEmpty() && ActorKeys.RemoveAndCopyValue(FObjectKey(Actor), Key))
        {
            for (const auto& Component : Actors.FindChecked(Key).Components)
                TrackedComponents.Remove(Component.Value);
            Actors.Remove(Key);
        }
    }

    bool CanUseObject(UObject* Object) const;
    void SweepTrackedObjects();
};

// Keep even the reverse object index per mount: an asset with no owning UWorld can
// legitimately have a different borrowed handle in each PIE client.
TMap<uint32, TUniquePtr<FActorSession>> ActorSessions;

FActorSession* ActorsForMount(uint32 Mount)
{
    if (!IsInGameThread() || !Mount || !FOrbitMountScope::Allows(Mount))
        return nullptr;
    const auto* Found = ActorSessions.Find(Mount);
    return Found && (*Found)->ActorMount ? Found->Get() : nullptr;
}

FActorSession* ActorsForKey(uint64 Key)
{
    return Key & WorldBit ? ActorsForMount(static_cast<uint32>(Key >> 32)) : nullptr;
}

FActorSession* ActorsForOwner(UWorld* World)
{
    // The caller also verifies actual object ownership. During an engine callback
    // outside a managed frame, only a real owner (or a single world) is unambiguous.
    if (const uint32 Mount = FOrbitMountScope::Current())
        return ActorsForMount(Mount);
    for (const auto& Pair : ActorSessions)
        if (World ? Pair.Value->ActorWorld.Get() == World : ActorSessions.Num() == 1)
            return Pair.Value->ActorMount ? Pair.Value.Get() : nullptr;
    return nullptr;
}

bool InCurrentWorld(UWorld* World, AActor* Actor)
{
    return World && !World->bIsTearingDown && IsValid(Actor) && !Actor->IsActorBeingDestroyed() &&
           Actor->GetWorld() == World;
}

bool FActorSession::CanUseObject(UObject* Object) const
{
    UWorld* World = ActorWorld.Get();
    if (!World || World->bIsTearingDown || !IsValid(Object))
        return false;
    UWorld* Owner = Object->GetWorld();
    if (ULevel* Level = Cast<ULevel>(Object))
        return Owner == World && World->ContainsLevel(Level);
    // Bound controls, like their UUserWidget, must belong to this specific PIE/game world.
    if (Object->IsA<UWidget>())
        return Owner == World && !Object->IsTemplate() &&
               !Object->HasAnyFlags(RF_BeginDestroyed | RF_FinishDestroyed);
    if (Cast<IOrbitObjectBinding>(Object))
    {
        if (Object->IsTemplate() || Object->HasAnyFlags(RF_BeginDestroyed | RF_FinishDestroyed))
            return false;
        return Owner == World || (!Owner && Object->IsA<UDataAsset>() && Object->IsAsset());
    }
    // Cooked assets may be shared between worlds and have no owning world.
    return !Owner || Owner == World;
}

// Wire values are shared with NativeObjectKind in UObject.cs.
enum class EOrbitObjectKind : uint8
{
    Invalid = 0,
    Level = 1,
    MaterialInterface = 2,
    MaterialInstanceDynamic = 3,
    PhysicalMaterial = 4,
    StaticMesh = 5,
    Texture = 6,
    Texture2D = 7,
    Material = 8,
    Object = 9,
    SoundBase = 10,
    DataAsset = 11,
    PrimaryDataAsset = 12,
    DataTable = 13,
    ManagedObject = 14
};

EOrbitObjectKind GetTrackedObjectKind(const UObject* Object)
{
    // A managed asset still needs its concrete C# proxy and script dispatch.
    if (Cast<IOrbitObjectBinding>(Object))
        return EOrbitObjectKind::ManagedObject;
    if (Object->IsA<ULevel>())
        return EOrbitObjectKind::Level;
    if (Object->IsA<UMaterialInstanceDynamic>())
        return EOrbitObjectKind::MaterialInstanceDynamic;
    if (Object->IsA<UMaterial>())
        return EOrbitObjectKind::Material;
    if (Object->IsA<UMaterialInterface>())
        return EOrbitObjectKind::MaterialInterface;
    if (Object->IsA<UPhysicalMaterial>())
        return EOrbitObjectKind::PhysicalMaterial;
    if (Object->IsA<UStaticMesh>())
        return EOrbitObjectKind::StaticMesh;
    if (Object->IsA<UTexture2D>())
        return EOrbitObjectKind::Texture2D;
    if (Object->IsA<UTexture>())
        return EOrbitObjectKind::Texture;
    if (Object->IsA<USoundBase>())
        return EOrbitObjectKind::SoundBase;
    if (Object->IsA<UPrimaryDataAsset>())
        return EOrbitObjectKind::PrimaryDataAsset;
    if (Object->IsA<UDataAsset>())
        return EOrbitObjectKind::DataAsset;
    if (Object->IsA<UDataTable>())
        return EOrbitObjectKind::DataTable;
    return EOrbitObjectKind::Object;
}

UClass* ResolveAssetClass(EOrbitObjectKind Kind)
{
    switch (Kind)
    {
    case EOrbitObjectKind::Object:
        return UObject::StaticClass();
    case EOrbitObjectKind::DataAsset:
        return UDataAsset::StaticClass();
    case EOrbitObjectKind::PrimaryDataAsset:
        return UPrimaryDataAsset::StaticClass();
    case EOrbitObjectKind::DataTable:
        return UDataTable::StaticClass();
    case EOrbitObjectKind::PhysicalMaterial:
        return UPhysicalMaterial::StaticClass();
    case EOrbitObjectKind::StaticMesh:
        return UStaticMesh::StaticClass();
    case EOrbitObjectKind::Texture:
        return UTexture::StaticClass();
    case EOrbitObjectKind::Texture2D:
        return UTexture2D::StaticClass();
    case EOrbitObjectKind::MaterialInterface:
        return UMaterialInterface::StaticClass();
    case EOrbitObjectKind::Material:
        return UMaterial::StaticClass();
    case EOrbitObjectKind::SoundBase:
        return USoundBase::StaticClass();
    default:
        return nullptr;
    }
}

void FActorSession::SweepTrackedObjects()
{
    for (auto It = TrackedObjects.CreateIterator(); It; ++It)
    {
        if (!CanUseObject(It.Value().ResolveObjectPtr()))
        {
            ObjectKeys.Remove(It.Value());
            It.RemoveCurrent();
        }
    }
    NextObjectSweep = FMath::Max(64, TrackedObjects.Num() * 2);
}
} // namespace

int32 CDECL SetScriptSink(uint32 Mount, FOrbitScriptSink Sink)
{
    auto* State = ActorsForMount(Mount);
    if (!State || !Sink || State->ScriptSink)
        return -1;
    State->ScriptSink = Sink;
    return 0;
}

// A scalar reply can be any int32, including the three interop error codes.
// Read a one-shot diagnostic only for an ambiguous reply, leaving the hot path
// and the size of the callback ABI unchanged. Old sinks reject this operation.
static FORCENOINLINE bool ReadScriptFailure(FOrbitScriptSink Sink, uint32 Mount, uint64 OwnerKey, uint32 ScriptId,
                                            EScriptOperation Operation, int32 Value)
{
    TCHAR Error[4096];
    const int32 Length = Sink(Mount, OwnerKey, ScriptId, static_cast<int32>(EScriptOperation::ReadFailure),
                              nullptr, UE_ARRAY_COUNT(Error), 0.f, static_cast<int32>(Operation), Error);
    if (Length <= 0 || Length >= static_cast<int32>(UE_ARRAY_COUNT(Error)))
        return false;
    Error[Length] = 0;
    const UObject* Receiver = ScriptId ? static_cast<UObject*>(ResolveActor(OwnerKey)) : ResolveTrackedObject(OwnerKey);
    const int32 Op = static_cast<int32>(Operation);
    const int32 Slot = Operation == EScriptOperation::CallFrame ? Value :
                       Operation >= EScriptOperation::FirstFunction ? Op - static_cast<int32>(EScriptOperation::FirstFunction) : -1;
    UE_LOG(LogTemp, Error, TEXT("Orbit managed callback failed on %s (operation %d, slot %d): %s"),
           *GetPathNameSafe(Receiver), Op, Slot, Error);
    return true;
}

int32 DispatchScript(uint64 OwnerKey, uint32 ScriptId, EScriptOperation Operation, const FString* Text, float Delta,
                     int32 Value, FOrbitCallFrame* Frame, int32* Status)
{
    if (Status) *Status = -1;
    if (!IsInGameThread() || !(OwnerKey & WorldBit))
        return -1;
    const uint32 ScriptMount = static_cast<uint32>(OwnerKey >> 32);
    const auto* Found = ActorSessions.Find(ScriptMount);
    if (!Found || !(*Found)->ScriptSink)
        return -1;
    const FOrbitScriptSink ScriptSink = (*Found)->ScriptSink;
    FOrbitMountScope Scope(ScriptMount);
    if (!ScriptId)
    {
        // Zero identifies a generated UObject. Only function calls can originate on that route.
        if (Operation != EScriptOperation::CallFrame && Operation < EScriptOperation::FirstFunction)
            return -1;
        if (!Cast<IOrbitObjectBinding>(ResolveTrackedObject(OwnerKey)))
            return -1;
    }
    // EndPlay still belongs to the retiring mount after its world handles have been invalidated.
    else if (Operation != EScriptOperation::End && !ResolveActor(OwnerKey))
        return -1;
    const int32 Reply = ScriptSink(ScriptMount, OwnerKey, ScriptId, static_cast<int32>(Operation), Text ? **Text : nullptr,
                                   Text ? Text->Len() : 0, Delta, Value, Frame);
    const bool bError = Reply < 0 && Reply >= -3 &&
                        ReadScriptFailure(ScriptSink, ScriptMount, OwnerKey, ScriptId, Operation, Value);
    if (Status) *Status = (bError || Operation == EScriptOperation::CallFrame) ? Reply : 0;
    return Reply;
}

bool MountActors(UWorld* World, uint32 Mount)
{
    if (!IsInGameThread() || !Mount || ActorSessions.Contains(Mount) || !IsValid(World) ||
        World->bIsTearingDown || !World->IsGameWorld())
        return false;
    auto State = MakeUnique<FActorSession>();
    State->ActorWorld = World;
    State->ActorMount = Mount;
    State->DestroyedHandler = World->AddOnActorDestroyedHandler(FOnActorDestroyed::FDelegate::CreateLambda(
        [Mount](AActor* Actor)
        {
            FOrbitMountScope Scope(Mount);
            if (auto* Owner = ActorsForMount(Mount))
                Owner->ForgetActor(Actor);
        }));
    ActorSessions.Add(Mount, MoveTemp(State));
    return true;
}

void UnmountActors(uint32 Mount)
{
    auto* State = ActorsForMount(Mount);
    if (!State)
        return;
    UWorld* World = State->ActorWorld.Get();
    if (World)
        World->RemoveOnActorDestroyedHandler(State->DestroyedHandler);

    // Invalidate every handle before releasing streams or destroying any actors.
    // Retain only this mount's script sink for the resulting EndPlay callbacks.
    State->ActorMount = 0;
    State->ActorWorld.Reset();
    auto Retired = MoveTemp(State->Actors);
    auto RetiredComponents = MoveTemp(State->TrackedComponents);
    auto RetiredLoads = MoveTemp(State->AssetLoads);
    auto RetiredTargets = MoveTemp(State->LatentTargets);
    State->ActorKeys.Reset();
    State->TrackedObjects.Reset();
    State->ObjectKeys.Reset();
    State->ClassKeys.Reset();
    State->ActorClasses.Reset();
    for (const auto& Pair : RetiredTargets)
        if (Pair.Value.IsValid()) Pair.Value->Cancel();
    for (const auto& Pair : RetiredLoads)
        Pair.Value.Release();
    // Borrowed actors belong to UE. Clear their bindings before destroying anything that can re-enter gameplay.
    for (const auto& Pair : Retired)
    {
        if (Pair.Value.bOwned)
            continue;
        if (AActor* Actor = Pair.Value.Actor.Get())
        {
            for (UActorComponent* Part : Actor->GetComponents())
            {
                if (auto* Script = IsValid(Part) ? FOrbitComponentBinding::From(Part) : nullptr)
                    Script->DetachActor(Pair.Key);
            }
        }
    }
    for (const auto& Pair : RetiredComponents)
    {
        const FTrackedComponent& Ref = Pair.Value;
        if (!Ref.bRuntime)
            continue;
        const FTrackedActor* Owner = Retired.Find(Ref.ActorKey);
        UActorComponent* Component = Ref.Component.Get();
        if (Owner && !Owner->bOwned && Component && !Component->IsBeingDestroyed() &&
            InCurrentWorld(World, Owner->Actor.Get()) && Component->GetOwner() == Owner->Actor.Get())
            Component->DestroyComponent();
    }
    for (const auto& Pair : Retired)
    {
        AActor* Actor = Pair.Value.Actor.Get();
        if (Pair.Value.bOwned && InCurrentWorld(World, Actor))
            Actor->Destroy();
    }
    ActorSessions.Remove(Mount);
}

FVector ToVector(const FOrbitVector& Value)
{
    return FVector(Value.X, Value.Y, Value.Z);
}

FOrbitVector FromVector(const FVector& Value)
{
    return {Value.X, Value.Y, Value.Z};
}

AActor* ResolveActor(uint64 Key)
{
    const auto* State = ActorsForKey(Key);
    const FTrackedActor* Ref = State ? State->Actors.Find(Key) : nullptr;
    AActor* Actor = Ref ? Ref->Actor.Get() : nullptr;
    return Actor && InCurrentWorld(State->ActorWorld.Get(), Actor) ? Actor : nullptr;
}

bool OwnsActor(uint64 Key)
{
    const auto* State = ActorsForKey(Key);
    const FTrackedActor* Ref = State ? State->Actors.Find(Key) : nullptr;
    return Ref && Ref->bOwned;
}

uint64 FindActorKey(AActor* Actor)
{
    if (!IsInGameThread() || !IsValid(Actor))
        return 0;
    const auto* State = ActorsForOwner(Actor->GetWorld());
    return State && InCurrentWorld(State->ActorWorld.Get(), Actor) ? State->ActorKeys.FindRef(FObjectKey(Actor)) : 0;
}

UWorld* ResolveWorld(uint32 Mount)
{
    const auto* State = ActorsForMount(Mount);
    UWorld* World = State ? State->ActorWorld.Get() : nullptr;
    return World && !World->bIsTearingDown ? World : nullptr;
}

bool HasMultipleOrbitWorlds()
{
    return IsInGameThread() && ActorSessions.Num() > 1;
}

uint64 RegisterScriptActor(AActor* Actor, uint32 AttemptedMount)
{
    if (!IsInGameThread() || !IsValid(Actor))
        return 0;
    const auto* State = ActorsForOwner(Actor->GetWorld());
    if (!State || !State->ScriptSink || State->ActorMount == AttemptedMount)
        return 0;
    return BorrowActor(Actor);
}

// An actor discovered through the world or a hit may have no script. Preserve any existing ownership.
uint64 BorrowActor(AActor* Actor)
{
    if (!IsInGameThread() || !IsValid(Actor))
        return 0;
    auto* State = ActorsForOwner(Actor->GetWorld());
    if (!State || !InCurrentWorld(State->ActorWorld.Get(), Actor))
        return 0;
    const FObjectKey ObjectKey(Actor);
    if (const uint64* Existing = State->ActorKeys.Find(ObjectKey))
        return *Existing;

    const uint64 Key = State->IssueWorldKey();
    if (Key)
    {
        State->Actors.Add(Key, FTrackedActor{Actor, {}, false});
        State->ActorKeys.Add(ObjectKey, Key);
    }
    return Key;
}

namespace
{
#if WITH_EDITOR
FString DynamicClassIdentity(const UClass* Class)
{
    const UObject* Defaults = Class->GetDefaultObject(false);
    if (!IsValid(Defaults))
        return {};
    if (const auto* Component = Cast<UOrbitBlueprintComponent>(Defaults))
        return Component->GetManagedName();
    if (const auto* Scene = Cast<UOrbitBlueprintSceneComponent>(Defaults))
        return Scene->GetManagedName();
    if (const auto* Object = Cast<UOrbitBlueprintObject>(Defaults))
        return Object->GetManagedName();
    FString Name;
    VisitOrbitBlueprintActor(Defaults, [&](const auto* Actor)
    {
        Name = Actor->GetManagedName();
        return true;
    });
    return Name;
}
#endif

#if !WITH_EDITOR
struct FCookedFactory
{
    uint64 Schema;
    TWeakObjectPtr<UClass> Cached;
};

// Only validated, saved C# classes get entries. Do not probe packages for
// ordinary native classes or silently use an incompatible class on load failure.
UClass* ResolveCookedClass(UClass* Native, const FString& Name)
{
    if (!Native)
        return nullptr;
    static TMap<UClass*, FCookedFactory> Factories = {
#include "OrbitCookedFactories.inl"
    };
    FCookedFactory* Factory = Factories.Find(Native);
    if (!Factory)
        return Native;
    if (UClass* Cached = Factory->Cached.Get())
        return Cached;

    const FString Asset = TEXT("CS_") + Native->GetName();
    const FString Path = TEXT("/Game/UnrealNet/Generated/") + Asset + TEXT(".") + Asset + TEXT("_C");
    UClass* Class = StaticLoadClass(UObject::StaticClass(), nullptr, *Path, nullptr, LOAD_NoRedirects);
    if (IsValid(Class) && Cast<UBlueprintGeneratedClass>(Class) &&
        Class->GetPathName().Equals(Path, OrbitNative::ReflectedNameCase) &&
        Class->HasAnyClassFlags(CLASS_Abstract) == Native->HasAnyClassFlags(CLASS_Abstract))
    {
        const UObject* Defaults = Class->GetDefaultObject();
        const auto Matches = [&](const auto* Script)
        {
            return IsValid(Script) && Script->GetManagedName().Equals(Name, ESearchCase::CaseSensitive) &&
                   Script->GetManagedSchema() == Factory->Schema;
        };
        // ACharacter derives from APawn. Verify the precise native family before using the
        // managed name and schema, including when loading a default player before world mount.
        const bool bMatches =
            Native->IsChildOf<ACharacter>() ? Matches(Cast<AOrbitBlueprintCharacter>(Defaults)) :
            Native->IsChildOf<APawn>() ? Matches(Cast<AOrbitBlueprintPawn>(Defaults)) :
            Native->IsChildOf<APlayerController>() ? Matches(Cast<AOrbitBlueprintPlayerController>(Defaults)) :
            Native->IsChildOf<ACameraActor>() ? Matches(Cast<AOrbitBlueprintCameraActor>(Defaults)) :
            Native->IsChildOf<AStaticMeshActor>() ? Matches(Cast<AOrbitBlueprintStaticMeshActor>(Defaults)) :
            Native->IsChildOf<AActor>() ? Matches(Cast<AOrbitBlueprintActor>(Defaults)) :
            Native->IsChildOf<USceneComponent>() ? Matches(Cast<UOrbitBlueprintSceneComponent>(Defaults)) :
            Native->IsChildOf<UActorComponent>() ? Matches(Cast<UOrbitBlueprintComponent>(Defaults)) :
            Matches(Cast<UOrbitBlueprintObject>(Defaults));
        if (bMatches)
        {
            Factory->Cached = Class;
            return Class;
        }
    }
    UE_LOG(LogTemp, Error, TEXT("Missing or incompatible cooked C# class %s for %s"), *Path, *Name);
    return nullptr;
}
#endif
} // namespace

UClass* ResolveManagedFactory(EManagedFactory Kind, const FString& Name)
{
#if WITH_EDITOR
    const auto ResolveEditor = [&Name](auto& Resolver) -> UClass*
    {
        return Resolver.IsBound() ? Resolver.Execute(Name) : nullptr;
    };
    UClass* Dynamic = Kind == EManagedFactory::Actor || Kind == EManagedFactory::ClassReference
                          ? ResolveEditor(FOrbitBridge::EditorActorResolver()) :
                      Kind == EManagedFactory::Object ? ResolveEditor(FOrbitBridge::EditorObjectResolver()) :
                                                         ResolveEditor(FOrbitBridge::EditorComponentResolver());
    if (Dynamic)
        return Kind == EManagedFactory::ClassReference && !DynamicClassIdentity(Dynamic).Equals(Name, ESearchCase::CaseSensitive)
                   ? nullptr : Dynamic;
#endif
    UClass* Native = nullptr;
    if (Kind == EManagedFactory::ClassReference)
        Native = FOrbitBridge::FindNativeReferenceClass(Name);
    else if (Kind == EManagedFactory::Actor)
        Native = OrbitFindManagedActorClass(Name);
    else if (Kind == EManagedFactory::Object)
        Native = OrbitFindManagedObjectClass(Name);
#if defined(ORBIT_HAS_MANAGED_COMPONENTS)
    else
        Native = OrbitFindManagedComponentClass(Name);
#endif
#if WITH_EDITOR
    return Native;
#else
    return ResolveCookedClass(Native, Name);
#endif
}

bool IsClassValue(const UClass* Base, const UClass* Value)
{
    if (!IsValid(Base))
        return false;
    if (!Value)
        return true;
    if (!IsValid(Value) || !Value->IsChildOf(Base) ||
        Value->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists))
        return false;
    if (Value->HasAnyClassFlags(CLASS_Native))
        return Value->GetOutermost()->GetName().StartsWith(TEXT("/Script/"), OrbitNative::ReflectedNameCase);
    if (!Cast<UBlueprintGeneratedClass>(Value) || !Value->GetName().EndsWith(TEXT("_C"), OrbitNative::ReflectedNameCase))
        return false;
#if WITH_EDITOR
    if (Value->GetOutermost() == GetTransientPackage())
    {
        const FString Name = DynamicClassIdentity(Value);
        auto& Resolver = FOrbitBridge::EditorActorResolver();
        return !Name.IsEmpty() && Resolver.IsBound() && Resolver.Execute(Name) == Value;
    }
#endif
    return Value->GetOutermost()->GetName().StartsWith(TEXT("/Game/"), OrbitNative::ReflectedNameCase);
}

UClass* ResolveClassValue(const FString& Path)
{
    if (!IsInGameThread())
        return nullptr;
    if (Path.StartsWith(TEXT("managed:"), ESearchCase::CaseSensitive))
        return ResolveManagedFactory(EManagedFactory::ClassReference, Path.Mid(8));
    // A selector is not an asset loader. A package path must already identify a loaded class.
    FString Package, Object;
    const bool bScript = Path.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive);
    if ((!bScript && !Path.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) &&
         !Path.StartsWith(TEXT("/Engine/Transient.UnrealNet_"), ESearchCase::CaseSensitive)) ||
        !Path.Split(TEXT("."), &Package, &Object) || Package.Len() >= NAME_SIZE || Object.IsEmpty() ||
        Object.Len() >= NAME_SIZE || Object.Contains(TEXT(".")) || Object.Contains(TEXT(":")) ||
        (!bScript && !Object.EndsWith(TEXT("_C"), ESearchCase::CaseSensitive)) || !FPackageName::IsValidObjectPath(Path))
        return nullptr;
    // A project may still redirect its legacy script package to the bridge for old maps.
    // Generated proxies address the exact, loaded module that UHT exported.
    UPackage* Outer = bScript ? FindObjectFast<UPackage>(nullptr, FName(*Package, FNAME_Find))
                             : FindPackage(nullptr, *Package);
    if (!Outer)
        return nullptr;
    const FName Name(*Object, FNAME_Find);
    UClass* Type = Name.IsNone() ? nullptr : FindObjectFast<UClass>(Outer, Name);
    return IsValid(Type) && Type->GetPathName().Equals(Path, OrbitNative::ReflectedNameCase) ? Type : nullptr;
}

void ConfigurePlayerDefaults(AGameModeBase& Mode, const FString& NativePawn, const FString& NativeController,
                             FString& Error)
{
    // InitGame runs before login, possession and the managed world mount. Resolve each
    // selection on the GameMode instance, without retaining PIE classes on a native CDO.
    FString Pawn = NativePawn;
    FString Controller = NativeController;
#if WITH_EDITOR
    FOrbitBridge::EditorPlayerDefaults().ExecuteIfBound(Pawn, Controller);
#endif
    const auto Resolve = [&Error](const FString& Prepared, const FString& Selected, UClass* Current,
                                  UClass* Fallback, UClass* Required) -> UClass*
    {
        // Respect an explicit override on a derived GameMode, including a disabled pawn.
        UClass* Generated = Prepared.IsEmpty() ? Fallback : OrbitFindManagedActorClass(Prepared);
        if (Current != Generated)
            return Current;
        if (Selected.IsEmpty())
            return Fallback;
        UClass* Type = ResolveManagedFactory(EManagedFactory::Actor, Selected);
        if (IsValid(Type) && Type->IsChildOf(Required) &&
            !Type->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
            return Type;
        Error = FString::Printf(TEXT("Cannot resolve C# default %s '%s'."), *Required->GetName(), *Selected);
        UE_LOG(LogTemp, Error, TEXT("%s"), *Error);
        return nullptr;
    };
    const auto* Defaults = GetDefault<AGameModeBase>();
    Mode.DefaultPawnClass = Resolve(NativePawn, Pawn, Mode.DefaultPawnClass.Get(), Defaults->DefaultPawnClass.Get(),
                                    APawn::StaticClass());
    Mode.PlayerControllerClass = Resolve(NativeController, Controller, Mode.PlayerControllerClass.Get(),
                                         Defaults->PlayerControllerClass.Get(), APlayerController::StaticClass());
}

// These actors are owned by the world and UE login/match flow. Ordinary
// spawning would bypass initialization or register an extra player state.
static bool IsFrameworkActor(const UClass* Class)
{
    return Class->IsChildOf<APlayerController>() || Class->IsChildOf<AGameModeBase>() ||
           Class->IsChildOf<AGameStateBase>() || Class->IsChildOf<APlayerState>();
}

static int32 TrackActorClass(uint32 Mount, UClass* Class, const FString& ObjectPath, uint64* Out)
{
    auto* State = ActorsForMount(Mount);
    if (!State)
        return -1;
    if (const uint64* Cached = State->ClassKeys.Find(ObjectPath))
    {
        if (State->ActorClasses.FindChecked(*Cached).Get() == Class)
        {
            *Out = *Cached;
            return 0;
        }
    }
    const uint64 Key = State->IssueWorldKey();
    if (!Key)
        return -2;
    State->ActorClasses.Add(Key, TStrongObjectPtr<UClass>(Class));
    State->ClassKeys.Add(ObjectPath, Key);
    *Out = Key;
    return 0;
}

int32 CDECL ReadActorClassProperty(uint64 Owner, const TCHAR* Name, int32 Length, const TCHAR* Base, int32 BaseLength,
                                   uint64* Out, TCHAR* Path, int32 Capacity)
{
    AActor* Actor = ResolveActor(Owner);
    if (!Actor) return -1;
    if (!Out || !Path || !Name || Length <= 0 || Length >= NAME_SIZE ||
        BaseLength < 0 || BaseLength >= NAME_SIZE || (BaseLength && !Base)) return -2;
    *Out = 0;
    const auto* Field = FindFProperty<FClassProperty>(Actor->GetClass(), FName(Length, Name, FNAME_Find));
    if (!Field || Field->MetaClass != AActor::StaticClass()) return -2;
    UClass* Class = Cast<UClass>(Field->GetObjectPropertyValue_InContainer(Actor));
    // A Blueprint may retain an old assignment after its managed constraint changes.
    // Incompatible settings behave like an empty class picker and let game code choose a fallback.
    if (!IsValid(Class) || !Class->IsChildOf(AActor::StaticClass()) ||
        IsFrameworkActor(Class) ||
        Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)) return 0;
    if (BaseLength)
    {
        UClass* Required = ResolveManagedFactory(EManagedFactory::Actor, FString(BaseLength, Base));
        if (ResolveActor(Owner) != Actor) return -1;
        if (!Required) return -2;
        if (!Class->IsChildOf(Required)) return 0;
    }
    const FString ObjectPath = Class->GetPathName();
    if (ObjectPath.Len() > Capacity) return -2;
    if (int32 Status = TrackActorClass(static_cast<uint32>(Owner >> 32), Class, ObjectPath, Out)) return Status;
    FMemory::Memcpy(Path, *ObjectPath, ObjectPath.Len() * sizeof(TCHAR));
    return ObjectPath.Len();
}

int32 CDECL LoadActorClass(uint32 Mount, const TCHAR* Path, int32 Length, uint64* Out)
{
    if (!IsInGameThread() || !Out || !Path || Length <= 0 || Length >= NAME_SIZE)
        return -2;
    *Out = 0;
    UWorld* World = ResolveWorld(Mount);
    if (!World)
        return -1;

    int32 NullIndex;
    if (FStringView(Path, Length).FindChar(0, NullIndex))
        return -2;
    const FString ObjectPath(Length, Path);
    constexpr TCHAR ManagedPrefix[] = TEXT("managed:");
    const bool bGenerated = ObjectPath.StartsWith(ManagedPrefix, ESearchCase::CaseSensitive);
    FString Package, ClassName;
    if (!bGenerated &&
        (!ObjectPath.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) ||
         !ObjectPath.Split(TEXT("."), &Package, &ClassName) ||
         !ClassName.Equals(FPackageName::GetShortName(Package) + TEXT("_C"), ESearchCase::CaseSensitive) ||
         !FPackageName::IsValidObjectPath(ObjectPath)))
        return -2;
    if (const uint64* Cached = ActorsForMount(Mount)->ClassKeys.Find(ObjectPath))
    {
        *Out = *Cached;
        return 0;
    }
    if (!bGenerated && !FPackageName::DoesPackageExist(Package))
        return -4;
    UClass* Class = nullptr;
    if (bGenerated)
    {
        Class = ResolveManagedFactory(EManagedFactory::Actor, ObjectPath.Mid(UE_ARRAY_COUNT(ManagedPrefix) - 1));
    }
    else
    {
        Class = StaticLoadClass(AActor::StaticClass(), nullptr, ObjectPath, {}, LOAD_NoWarn | LOAD_Quiet | LOAD_NoRedirects);
    }
    // Package loading can run callbacks that end the current session.
    if (ResolveWorld(Mount) != World)
        return -1;
    if (!IsValid(Class) || (!bGenerated && !Cast<UBlueprintGeneratedClass>(Class)) ||
        !Class->IsChildOf(AActor::StaticClass()) ||
        Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
        return -4;
    if (IsFrameworkActor(Class))
        return -3;
    return TrackActorClass(Mount, Class, ObjectPath, Out);
}

static int32 SpawnTrackedActor(uint32 Mount, UClass* Class, const FOrbitVector* Position, uint64* Out)
{
    if (!IsInGameThread() || !Position || !Out)
        return -2;
    *Out = 0;
    UWorld* World = ResolveWorld(Mount);
    if (!World)
        return -1;
    if (!FMath::IsFinite(Position->X) || !FMath::IsFinite(Position->Y) || !FMath::IsFinite(Position->Z))
        return -2;

    const uint64 Key = ActorsForMount(Mount)->IssueWorldKey();
    if (!Key)
        return -2;
    const bool TargetPoint = Class == ATargetPoint::StaticClass();
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    if (TargetPoint)
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    // BeginPlay and Blueprint events can run inside SpawnActor. Publish the owner before either callback.
    FObjectKey Pending;
#if UE_VERSION_OLDER_THAN(5, 9, 0)
    auto& PreSpawn = Params.CustomPreSpawnInitalization;
#else
    auto& PreSpawn = Params.CustomPreSpawnInitialization;
#endif
    PreSpawn = [Mount, Key, &Pending](AActor* Spawned) {
        auto* State = ActorsForMount(Mount);
        if (!State)
            return;
        Pending = FObjectKey(Spawned);
        State->Actors.Add(Key, FTrackedActor{Spawned, {}, true});
        State->ActorKeys.Add(Pending, Key);
    };
    AActor* Actor = World->SpawnActor<AActor>(Class, ToVector(*Position), FRotator::ZeroRotator, Params);
    if (!InCurrentWorld(World, Actor))
    {
        if (auto* State = ActorsForMount(Mount); State && State->Actors.Remove(Key))
            State->ActorKeys.Remove(Pending);
        return -5;
    }
    if (ResolveActor(Key) != Actor || (TargetPoint && !Actor->GetRootComponent()))
    {
        Actor->Destroy();
        return -2;
    }
    if (TargetPoint)
        Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
    Actor->Tags.AddUnique(TEXT("Orbit.Managed"));
    // Components may also be registered late by a construction script.
    for (UActorComponent* Part : TInlineComponentArray<UActorComponent*>(Actor))
    {
        auto* Script = IsValid(Part) ? FOrbitComponentBinding::From(Part) : nullptr;
        if (Script && (!Script->BindRegisteredActor() || ResolveActor(Key) != Actor))
        {
            if (InCurrentWorld(World, Actor))
                Actor->Destroy();
            return -5;
        }
    }
    *Out = Key;
    return 0;
}

int32 CDECL GetActorLocations(uint32 Mount, const uint64* Keys, int32 Count, FOrbitVector* Out)
{
    if (!IsInGameThread() || !Keys || !Out || Count <= 0 || Count > 512) return -2;
    const auto* State = ActorsForMount(Mount);
    UWorld* World = State ? State->ActorWorld.Get() : nullptr;
    if (!World) return -1;
    AActor* Actors[512];
    for (int32 I = 0; I < Count; ++I)
    {
        if (static_cast<uint32>(Keys[I] >> 32) != Mount || !(Keys[I] & WorldBit)) return -2;
        const auto* Entry = State->Actors.Find(Keys[I]);
        Actors[I] = Entry ? Entry->Actor.Get() : nullptr;
        if (!InCurrentWorld(World, Actors[I])) return -1;
    }
    for (int32 I = 0; I < Count; ++I)
        Out[I] = FromVector(Actors[I]->K2_GetActorLocation());
    return 0;
}

int32 CDECL SpawnTargetPoint(uint32 Mount, const FOrbitVector* Position, uint64* Out)
{
    if (!IsInGameThread())
        return -2;
    return SpawnTrackedActor(Mount, ATargetPoint::StaticClass(), Position, Out);
}

int32 CDECL SpawnActor(uint64 ClassKey, const FOrbitVector* Position, uint64* Out)
{
    if (!IsInGameThread() || !Out)
        return -2;
    *Out = 0;
    const auto* State = ActorsForKey(ClassKey);
    const auto* Class = State ? State->ActorClasses.Find(ClassKey) : nullptr;
    if (!Class || !IsValid(Class->Get()))
        return -1;
    return SpawnTrackedActor(State->ActorMount, Class->Get(), Position, Out);
}

int32 CDECL ActorIsValid(uint64 Key, uint8* Out)
{
    if (!IsInGameThread() || !Out)
        return -2;
    *Out = ResolveActor(Key) ? 1 : 0;
    return 0;
}

int32 CDECL DestroyActor(uint64 Key)
{
    AActor* Actor = ResolveActor(Key);
    if (!Actor)
        return -1;
    if (!OwnsActor(Key))
        return -3;
    return Actor->Destroy() ? 0 : -2;
}

UActorComponent* ResolveActorComponent(uint64 Key)
{
    auto* State = ActorsForKey(Key);
    if (!State)
        return nullptr;
    const FTrackedComponent* Ref = State->TrackedComponents.Find(Key);
    if (!Ref)
        return nullptr;
    AActor* Actor = ResolveActor(Ref->ActorKey);
    UActorComponent* Component = Ref->Component.Get();
    if (!Actor || !Component || Component->IsBeingDestroyed() || Component->GetOwner() != Actor)
        return nullptr;
    return Component;
}

USceneComponent* ResolveSceneComponent(uint64 Key)
{
    return Cast<USceneComponent>(ResolveActorComponent(Key));
}

UPrimitiveComponent* ResolvePrimitiveComponent(uint64 Key)
{
    return Cast<UPrimitiveComponent>(ResolveActorComponent(Key));
}

UObject* ResolveTrackedObject(uint64 Key)
{
    auto* State = ActorsForKey(Key);
    if (!State)
        return nullptr;
    const FObjectKey* Ref = State->TrackedObjects.Find(Key);
    if (!Ref)
        return nullptr;
    UObject* Object = Ref->ResolveObjectPtr();
    if (State->CanUseObject(Object))
        return Object;
    State->ObjectKeys.Remove(*Ref);
    State->TrackedObjects.Remove(Key);
    return nullptr;
}

int32 TrackObject(UObject* Object, uint64* Out)
{
    if (!IsInGameThread() || !Out)
        return -2;
    *Out = 0;
    if (!Object)
        return 0;
    auto* State = IsValid(Object) ? ActorsForOwner(Object->GetWorld()) : nullptr;
    if (!State || !State->CanUseObject(Object))
        return -1;
    const FObjectKey Ref(Object);
    if (const uint64* Existing = State->ObjectKeys.Find(Ref))
    {
        *Out = *Existing;
        return 0;
    }
    if (State->TrackedObjects.Num() >= State->NextObjectSweep)
        State->SweepTrackedObjects();
    const uint64 Key = State->IssueWorldKey();
    if (!Key)
        return -2;
    State->TrackedObjects.Add(Key, Ref);
    State->ObjectKeys.Add(Ref, Key);
    *Out = Key;
    return 0;
}

int32 CDECL SweepManagedObjects(uint32 Mount, const uint64* Keys, uint8* Alive, int32 Count)
{
    if (!IsInGameThread() || !Keys || !Alive || Count <= 0 || Count > 512) return -2;
    auto* State = ActorsForMount(Mount);
    if (!State) return -1;
    for (int32 I = 0; I < Count; ++I)
    {
        if (ActorsForKey(Keys[I]) != State) return -2;
    }
    for (int32 I = 0; I < Count; ++I)
        Alive[I] = ResolveTrackedObject(Keys[I]) != nullptr ? 1 : 0;
    return 0;
}

int32 CDECL ObjectKind(uint64 Key, uint8* Out)
{
    if (!IsInGameThread() || !Out)
        return -2;
    const UObject* Object = ResolveTrackedObject(Key);
    *Out = Object ? static_cast<uint8>(GetTrackedObjectKind(Object)) : 0;
    return 0;
}

// The object ABI also carries read-only subsystem lookups. Never construct a second
// instance or use a Blueprint factory in place of the registered native class.
static int32 FindManagedSubsystem(uint32 Mount, UWorld* World, FString& Route, uint64* Out)
{
    if (!World->IsGameWorld())
        return 0;
    enum class EScope : uint8 { World, Game, Local };
    EScope Scope;
    if (Route.RemoveFromStart(TEXT("world:"), ESearchCase::CaseSensitive))
        Scope = EScope::World;
    else if (Route.RemoveFromStart(TEXT("game:"), ESearchCase::CaseSensitive))
        Scope = EScope::Game;
    else if (Route.RemoveFromStart(TEXT("local:"), ESearchCase::CaseSensitive))
        Scope = EScope::Local;
    else
        return -2;
    if (Route.IsEmpty() || Route.Len() >= NAME_SIZE)
        return -2;
    UClass* Class = OrbitFindManagedObjectClass(Route);
    if (!IsValid(Class) || !Class->HasAnyClassFlags(CLASS_Native) ||
        Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
        !Class->ImplementsInterface(UOrbitObjectBinding::StaticClass()))
        return -4;

    USubsystem* System = nullptr;
    UObject* Owner = nullptr;
    if (Scope == EScope::World)
    {
        if (!Class->IsChildOf<UWorldSubsystem>())
            return -4;
        Owner = World;
        System = World->GetSubsystemBase(Class);
    }
    else
    {
        const bool bLocal = Scope == EScope::Local;
        if (bLocal ? !Class->IsChildOf<ULocalPlayerSubsystem>() : !Class->IsChildOf<UGameInstanceSubsystem>())
            return -4;
        UGameInstance* Game = World->GetGameInstance();
        if (!IsValid(Game) || Game->GetWorld() != World)
            return 0;
        if (bLocal)
        {
            ULocalPlayer* Player = Game->GetFirstGamePlayer();
            if (!IsValid(Player) || Player->GetWorld() != World)
                return 0;
            Owner = Player;
            System = Player->GetSubsystemBase(Class);
        }
        else
        {
            Owner = Game;
            System = Game->GetSubsystemBase(Class);
        }
    }
    if (!IsValid(System) || ResolveWorld(Mount) != World)
        return 0;
    // UE may fall back to the first derived instance if an exact subsystem is absent.
    if (System->GetClass() != Class || System->GetOuter() != Owner)
        return -4;
    const auto* Binding = Cast<IOrbitObjectBinding>(System);
    const TCHAR* Type = Binding ? Binding->OrbitManagedType() : nullptr;
    if (!Type || !Route.Equals(Type, ESearchCase::CaseSensitive))
        return -4;
    return TrackObject(System, Out);
}

static int32 ReadFrameworkObject(UWorld& World, const FString& Request, uint64* Out)
{
    if (Request.Equals(TEXT("framework:instance"), ESearchCase::CaseSensitive))
    {
        UGameInstance* Instance = World.GetGameInstance();
        if (!IsValid(Instance) || Instance->GetWorld() != &World || !Cast<IOrbitObjectBinding>(Instance))
            return 0;
        return TrackObject(Instance, Out);
    }

    AActor* Target = nullptr;
    constexpr TCHAR PlayerPrefix[] = TEXT("framework:player:");
    if (Request.Equals(TEXT("framework:mode"), ESearchCase::CaseSensitive))
        Target = World.GetAuthGameMode();
    else if (Request.Equals(TEXT("framework:state"), ESearchCase::CaseSensitive))
        Target = World.GetGameState();
    else if (Request.StartsWith(PlayerPrefix, ESearchCase::CaseSensitive))
    {
        const FStringView Number = FStringView(Request).RightChop(UE_ARRAY_COUNT(PlayerPrefix) - 1);
        if (Number.IsEmpty() || Number.Len() > 10)
            return -2;
        int64 Index = 0;
        for (TCHAR Digit : Number)
        {
            if (Digit < '0' || Digit > '9')
                return -2;
            Index = Index * 10 + (Digit - '0');
        }
        if (Index > MAX_int32)
            return -2;
        const AGameStateBase* State = World.GetGameState();
        if (IsValid(State) && State->PlayerArray.IsValidIndex(static_cast<int32>(Index)))
            Target = State->PlayerArray[static_cast<int32>(Index)].Get();
    }
    else
        return -2;

    // Discovery may precede BeginPlay, especially during login. Never spawn or
    // start a script from a getter. A later lookup sees the registered handle.
    *Out = FindActorKey(Target);
    return 0;
}

int32 CDECL NetworkSubobject(uint64 OwnerKey, const TCHAR* Type, int32 Length, uint64* Key)
{
    if (!IsInGameThread() || !Key)
        return -2;
    AActor* Owner = ResolveActor(OwnerKey);
    auto* Binding = Cast<IOrbitManagedOwner>(Owner);
    if (!Binding || !Owner->HasAuthority() || Owner->GetNetMode() == NM_Client ||
        !Owner->IsUsingRegisteredSubObjectList())
        return -3;
    if (!Type && Length == 0)
        return Binding->SetNetworkObject(ResolveTrackedObject(*Key), false) ? 0 : -4;
    int32 NullIndex;
    if (!Type || Length <= 0 || Length >= NAME_SIZE || FStringView(Type, Length).FindChar(0, NullIndex))
        return -2;
    *Key = 0;
    UClass* Class = ResolveManagedFactory(EManagedFactory::Object, FString(Length, Type));
    if (!IsValid(Class) || !Class->IsChildOf<UOrbitManagedObject>() ||
        Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
        !Class->GetDefaultObject()->IsSupportedForNetworking() || Owner != ResolveActor(OwnerKey))
        return -4;
    UObject* Object = NewObject<UObject>(Owner, Class, NAME_None, RF_Transient);
    if (!IsValid(Object) || Owner != ResolveActor(OwnerKey) || !Binding->SetNetworkObject(Object, true))
        return -4;
    const int32 Result = TrackObject(Object, Key);
    if (Result != 0)
        Binding->SetNetworkObject(Object, false);
    return Result;
}

int32 CDECL NewManagedObject(uint32 Mount, const TCHAR* ManagedType, int32 Length, uint64* Out)
{
    constexpr int32 MaxPrefix = UE_ARRAY_COUNT(TEXT("subsystem:world:")) - 1;
    if (!Out || !ManagedType || Length <= 0 || Length >= NAME_SIZE + MaxPrefix)
        return -2;
    *Out = 0;
    UWorld* World = ResolveWorld(Mount);
    if (!World)
        return -1;
    int32 NullIndex;
    if (FStringView(ManagedType, Length).FindChar(0, NullIndex))
        return -2;
    FString Name(Length, ManagedType);
    if (Name.RemoveFromStart(TEXT("subsystem:"), ESearchCase::CaseSensitive))
        return FindManagedSubsystem(Mount, World, Name, Out);
    if (Length >= NAME_SIZE)
        return -2;
    if (Name.StartsWith(TEXT("framework:"), ESearchCase::CaseSensitive))
        return ReadFrameworkObject(*World, Name, Out);
    UClass* Class = ResolveManagedFactory(EManagedFactory::Object, Name);
    if (ResolveWorld(Mount) != World)
        return -1;
    // Engine-owned instances must be obtained from their owner or specialized factory.
    if (!IsValid(Class) || !Class->ImplementsInterface(UOrbitObjectBinding::StaticClass()) ||
        Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
        !Class->ClassWithin || !World->IsA(Class->ClassWithin) || Class->IsChildOf<USubsystem>() ||
        Class->IsChildOf<UGameInstance>() || Class->IsChildOf<UUserWidget>() ||
        Class->IsChildOf<AActor>() || Class->IsChildOf<UActorComponent>())
        return -4;

    // The world supplies context. A UPROPERTY on a live owner keeps the object alive across GC.
    UObject* Object = NewObject<UObject>(World, Class, NAME_None, RF_Transient);
    if (ResolveWorld(Mount) != World || !IsValid(Object))
        return -1;
    return TrackObject(Object, Out);
}

int32 CDECL ReadManagedObjectType(uint64 Key, TCHAR* Out, int32 Capacity)
{
    if (!Out || Capacity < 0)
        return -2;
    const auto* Object = Cast<IOrbitObjectBinding>(ResolveTrackedObject(Key));
    if (!Object)
        return -1;
    const TCHAR* Type = Object->OrbitManagedType();
    if (!Type || !*Type)
        return -3;
    const int32 Length = FCString::Strlen(Type);
    if (Length <= Capacity)
        FMemory::Memcpy(Out, Type, Length * sizeof(TCHAR));
    return Length;
}

static int32 CopyObjectName(const UObject* Object, TCHAR* Out, int32 Capacity)
{
    if (!IsInGameThread() || !Out || Capacity < 0)
        return -2;
    if (!Object)
        return -1;
    const FString Name = Object->GetName();
    if (Name.Len() <= Capacity)
        FMemory::Memcpy(Out, *Name, Name.Len() * sizeof(TCHAR));
    return Name.Len();
}

int32 CDECL GetObjectName(uint64 Key, TCHAR* Out, int32 Capacity)
{
    return CopyObjectName(ResolveTrackedObject(Key), Out, Capacity);
}

static int32 TrackLoadedAsset(UObject* Asset, UClass* Expected, uint64* Out)
{
    if (!IsValid(Asset) || !Asset->IsA(Expected)) return -4;
    // Generic loads must not expose levels, gameplay objects, classes or packages
    // as borrowed content. Keep the same gate for streaming and blocking requests.
    if (Expected == UObject::StaticClass() &&
        (!Asset->IsAsset() || Asset->IsA<UWorld>() || Asset->IsA<ULevel>() ||
         Asset->IsA<AActor>() || Asset->IsA<UActorComponent>() || Asset->IsA<UClass>() || Asset->IsA<UPackage>()))
        return -4;
    return TrackObject(Asset, Out);
}

static int32 RequestAsset(uint32 Mount, uint8 Kind, const TCHAR* Path, int32 Length, uint64* Out, bool bAsync)
{
    if (!IsInGameThread() || !Path || !Out || Length <= 0 || Length >= NAME_SIZE)
        return -2;
    *Out = 0;
    UWorld* World = ResolveWorld(Mount);
    if (!World)
        return -1;

    int32 NullIndex;
    if (FStringView(Path, Length).FindChar(0, NullIndex))
        return -2;
    FOrbitMountScope Scope(Mount);
    UClass* AssetClass = ResolveAssetClass(static_cast<EOrbitObjectKind>(Kind));
    if (!AssetClass)
        return -3;
    FString ObjectPath(Length, Path);
    FString Package, AssetName;
    if (!ObjectPath.Split(TEXT("."), &Package, &AssetName))
    {
        Package = ObjectPath;
        ObjectPath += TEXT(".");
        ObjectPath += FPackageName::GetShortName(Package);
    }
    else if (!AssetName.Equals(FPackageName::GetShortName(Package), ESearchCase::CaseSensitive))
        return -2;
    if (ObjectPath.Len() >= NAME_SIZE || !FPackageName::IsValidObjectPath(ObjectPath))
        return -2;
    // Mounted plugins are eligible only for paths actually registered with the primary asset manager.
    if (!ObjectPath.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) &&
        !ObjectPath.StartsWith(TEXT("/Engine/"), ESearchCase::CaseSensitive) &&
        (!UAssetManager::IsInitialized() || !UAssetManager::Get().GetPrimaryAssetIdForPath(FSoftObjectPath(ObjectPath)).IsValid()))
        return -2;

    if (bAsync)
    {
        // Let streaming report a missing package without a synchronous filesystem lookup.
        const uint64 Key = ActorsForMount(Mount)->IssueWorldKey();
        if (!Key)
            return -2;
        auto Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(FSoftObjectPath(ObjectPath));
        if (!Handle)
            return -4;
        FAssetLoad Load{MoveTemp(Handle), AssetClass, {}};
        if (ResolveWorld(Mount) != World)
        {
            Load.Release();
            return -1;
        }
        ActorsForMount(Mount)->AssetLoads.Add(Key, MoveTemp(Load));
        *Out = Key;
        return 0;
    }

    // Data assets and tables authored in the editor can be live before their first save.
    if (AssetClass == UObject::StaticClass() || AssetClass->IsChildOf<UDataAsset>() ||
        AssetClass == UDataTable::StaticClass())
    {
        if (UPackage* Outer = FindPackage(nullptr, *Package))
        {
            const FName Id(*FPackageName::GetShortName(Package), FNAME_Find);
            UObject* Existing = Id.IsNone() ? nullptr : FindObjectFast<UObject>(Outer, Id);
            if (IsValid(Existing) && (Existing->IsA<UDataAsset>() || Existing->IsA<UDataTable>()) &&
                !Existing->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad | RF_NeedPostLoadSubobjects) &&
                Existing->IsAsset() && Existing->GetPathName().Equals(ObjectPath, OrbitNative::ReflectedNameCase))
                return TrackLoadedAsset(Existing, AssetClass, Out);
        }
    }
    if (!FPackageName::DoesPackageExist(Package))
        return -4;

    UObject* Asset = StaticLoadObject(AssetClass, nullptr, ObjectPath, {}, LOAD_NoWarn | LOAD_Quiet | LOAD_NoRedirects);
    if (ResolveWorld(Mount) != World)
        return -1;
    return TrackLoadedAsset(Asset, AssetClass, Out);
}

int32 CDECL LoadAsset(uint32 Mount, uint8 Kind, const TCHAR* Path, int32 Length, uint64* Out)
{
    return RequestAsset(Mount, Kind, Path, Length, Out, false);
}

int32 CDECL BeginLoadAsset(uint32 Mount, uint8 Kind, const TCHAR* Path, int32 Length, uint64* Out)
{
    return RequestAsset(Mount, Kind, Path, Length, Out, true);
}

int32 CDECL BeginPrimaryAsset(uint32 Mount, uint8 Kind, const TCHAR* Path, int32 Length, uint64* Out)
{
    if (!IsInGameThread() || !Path || !Out || Length <= 0 || Length >= NAME_SIZE) return -2;
    *Out = 0;
    UWorld* World = ResolveWorld(Mount);
    if (!World || !UAssetManager::IsInitialized()) return -1;
    int32 Null;
    if (FStringView(Path, Length).FindChar(0, Null)) return -2;
    FOrbitMountScope Scope(Mount);
    FAssetLoad Load;
    Load.AssetClass = ResolveAssetClass(static_cast<EOrbitObjectKind>(Kind));
    if (!Load.AssetClass) return -3;
    const FSoftObjectPath ObjectPath(FString(Length, Path));
    const FPrimaryAssetId Id = UAssetManager::Get().GetPrimaryAssetIdForPath(ObjectPath);
    if (!Id.IsValid()) return -4;
    const uint64 Key = ActorsForMount(Mount)->IssueWorldKey();
    if (!Key) return -2;
    Load.Node.Reset(UOrbitAsyncAsset::PreloadPrimaryAsset(World, Id));
    if (!Load.Node.IsValid()) return -4;
    Load.Node->Activate();
    if (ResolveWorld(Mount) != World)
    {
        Load.Release();
        return -1;
    }
    ActorsForMount(Mount)->AssetLoads.Add(Key, MoveTemp(Load));
    *Out = Key;
    return 0;
}

// 0 allocates an isolated callback, 1 polls, 2 unconditionally releases it.
int32 CDECL LatentAction(uint32 Mount, int32 Operation, uint64* Key)
{
    if (!IsInGameThread() || !Key || Operation < 0 || Operation > 2) return -2;
    auto* State = ActorsForMount(Mount);
    if (!State) return -1;
    FOrbitMountScope Scope(Mount);
    if (Operation == 2)
    {
        if (auto* Target = State->LatentTargets.Find(*Key))
        {
            if (Target->IsValid()) (*Target)->Cancel();
            State->LatentTargets.Remove(*Key);
        }
        return 0;
    }
    UWorld* World = ResolveWorld(Mount);
    if (!World) return -1;
    if (Operation == 0)
    {
        auto* Callback = NewObject<UOrbitLatentCallback>(World);
        const int32 Status = TrackObject(Callback, Key);
        if (Status == 0) State->LatentTargets.Emplace(*Key, TStrongObjectPtr<UOrbitLatentCallback>(Callback));
        return Status;
    }
    const auto* Target = State->LatentTargets.Find(*Key);
    if (!Target || !Target->IsValid()) return -1;
    if ((*Target)->bDone) return 0;
    return World->GetLatentActionManager().GetNumActionsForObject(Target->Get()) > 0 ? 1 : -4;
}

int32 CDECL PollLoadAsset(uint64 Request, uint64* Out)
{
    if (!IsInGameThread() || !Out)
        return -2;
    *Out = 0;
    const auto* State = ActorsForKey(Request);
    const FAssetLoad* Load = State ? State->AssetLoads.Find(Request) : nullptr;
    if (!Load || !ResolveWorld(State->ActorMount))
        return -1;
    FOrbitMountScope Scope(State->ActorMount);
    if (Load->Node.IsValid())
        return Load->Node->IsFinished() ? TrackLoadedAsset(Load->Node->GetResult(), Load->AssetClass, Out) : 1;
    if (!Load->Handle || !Load->Handle->IsActive())
        return -4;
    if (!Load->Handle->HasLoadCompleted())
        return 1;
    // TrackObject creates a weak proxy. Keep the streamable handle alive through the await continuation.
    UObject* Asset = Load->Handle->GetLoadedAsset();
    return TrackLoadedAsset(Asset, Load->AssetClass, Out);
}

int32 CDECL ReleaseLoadAsset(uint64 Request)
{
    if (!IsInGameThread())
        return -2;
    FAssetLoad Load;
    auto* State = ActorsForKey(Request);
    if (!State || !State->AssetLoads.RemoveAndCopyValue(Request, Load))
        return -1;
    Load.Release();
    return 0;
}

int32 PendingAssetCount(uint32 Mount)
{
    const auto* State = ActorsForMount(Mount);
    return State ? State->AssetLoads.Num() : 0;
}

static int32 FindOrTrackComponent(uint64 ActorKey, UActorComponent* Component, uint64* Out)
{
    // Traces and overlap notifications repeatedly visit the same bodies. Look them up by object
    // identity without resolving every other component on the owner on every contact.
    auto* State = ActorsForKey(ActorKey);
    if (!State)
        return -1;
    auto& Owner = State->Actors.FindChecked(ActorKey);
    auto& Keys = Owner.Components;
    const FObjectKey ObjectKey(Component);
    if (const uint64* Existing = Keys.Find(ObjectKey))
    {
        *Out = *Existing;
        return 0;
    }
    // Construction scripts can replace components without destroying their actor.
    if (Keys.Num() >= Owner.NextComponentSweep)
    {
        for (auto It = Keys.CreateIterator(); It; ++It)
        {
            if (!ResolveActorComponent(It.Value()))
            {
                State->TrackedComponents.Remove(It.Value());
                It.RemoveCurrent();
            }
        }
        Owner.NextComponentSweep = FMath::Max(16, Keys.Num() * 2);
    }
    const uint64 Key = State->IssueWorldKey();
    if (!Key)
        return -2;
    State->TrackedComponents.Add(Key, FTrackedComponent{Component, ActorKey});
    Keys.Add(ObjectKey, Key);
    *Out = Key;
    return 0;
}

int32 TrackActorComponent(UActorComponent* Component, uint64* Out)
{
    if (!IsInGameThread() || !Out)
        return -2;
    *Out = 0;
    if (!Component)
        return 0;
    if (!IsValid(Component) || Component->IsBeingDestroyed())
        return -1;
    AActor* Owner = Component->GetOwner();
    if (!IsValid(Owner) || Owner->IsActorBeingDestroyed())
        return -1;
    const uint64 ActorKey = BorrowActor(Owner);
    return ActorKey ? FindOrTrackComponent(ActorKey, Component, Out) : -3;
}

int32 TrackSceneComponent(USceneComponent* Component, uint64* Out)
{
    return TrackActorComponent(Component, Out);
}

static int32 CreateRuntimeComponent(uint64 ActorKey, UClass* ComponentClass, uint64* Out, bool bManaged,
                                    FName StableName = NAME_None)
{
    if (!IsInGameThread() || !Out)
        return -2;
    *Out = 0;
    AActor* Actor = ResolveActor(ActorKey);
    if (!Actor)
        return -1;
    // Built-in kinds and managed names have separate creation lists.
    if (!IsValid(ComponentClass) || !ComponentClass->IsChildOf(UActorComponent::StaticClass()) ||
        (ComponentClass->IsChildOf(UOrbitScriptComponent::StaticClass()) ||
         ComponentClass->IsChildOf(UOrbitScriptSceneComponent::StaticClass())) != bManaged ||
        ComponentClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
        return -3;
    USceneComponent* Root = Actor->GetRootComponent();
    if (ComponentClass->IsChildOf(USceneComponent::StaticClass()) &&
        (!IsValid(Root) || Root->IsBeingDestroyed() || !Root->IsRegistered()))
        return -2;

    if (!StableName.IsNone() && StaticFindObjectFast(UObject::StaticClass(), Actor, StableName))
        return -4;
    UActorComponent* Component = NewObject<UActorComponent>(Actor, ComponentClass, StableName, RF_Transient);
    if (!StableName.IsNone())
        Component->SetNetAddressable();
    Actor->AddInstanceComponent(Component);
    USceneComponent* Scene = Cast<USceneComponent>(Component);
    if (Scene)
    {
        Scene->SetMobility(EComponentMobility::Movable);
        if (UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Scene))
        {
            Primitive->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName, false);
            Primitive->SetGenerateOverlapEvents(false);
        }
        if (Scene->IsA<UCameraComponent>())
            Scene->SetAutoActivate(false);
        Scene->SetupAttachment(Root);
    }
    Component->RegisterComponent();

    // Registration can run BeginPlay, including queries that already assigned this component a key.
    if (!IsValid(Component) || Component->IsBeingDestroyed())
        return -1;
    const bool bOwnerAlive = ResolveActor(ActorKey) == Actor && Component->GetOwner() == Actor;
    const auto* Binding = bManaged ? FOrbitComponentBinding::From(Component) : nullptr;
    if (bOwnerAlive && Component->IsRegistered() &&
        (bManaged ? Binding && Binding->IsScriptBound() : !Scene || Scene->GetAttachParent() == Root) &&
        FindOrTrackComponent(ActorKey, Component, Out) == 0)
    {
        ActorsForKey(*Out)->TrackedComponents.FindChecked(*Out).bRuntime = true;
        return 0;
    }
    Component->DestroyComponent();
    return bOwnerAlive ? -2 : -1;
}

int32 AddRuntimeComponent(uint64 ActorKey, UClass* ComponentClass, const TCHAR* Name, int32 Length, uint64* Out)
{
    if (!Name && Length == 0)
        return CreateRuntimeComponent(ActorKey, ComponentClass, Out, false);
    if (!IsInGameThread() || !Name || Length <= 0 || Length > 128)
        return -4;
    for (const TCHAR C : FStringView(Name, Length))
        if (!(C >= 'A' && C <= 'Z') && !(C >= 'a' && C <= 'z') && !(C >= '0' && C <= '9') && C != '_')
            return -4;
    const FName StableName(*(FString(TEXT("OrbitNet_")) + FString(Length, Name)));
    return CreateRuntimeComponent(ActorKey, ComponentClass, Out, false, StableName);
}

int32 CDECL AddManagedComponent(uint64 ActorKey, const TCHAR* ManagedType, int32 Length, uint64* Out)
{
    if (!IsInGameThread() || !Out || !ManagedType || Length <= 0 || Length >= NAME_SIZE)
        return -2;
    *Out = 0;
    const FStringView Name(ManagedType, Length);
    int32 NullIndex;
    if (Name.FindChar(0, NullIndex))
        return -2;
    if (!ResolveActor(ActorKey))
        return -1;
    if (UClass* Type = ResolveManagedFactory(EManagedFactory::Component, FString(Name)))
        return CreateRuntimeComponent(ActorKey, Type, Out, true);
    return -4;
}

int32 CDECL DestroyComponent(uint64 Key)
{
    UActorComponent* Component = ResolveActorComponent(Key);
    if (!Component)
        return -1;
    auto* State = ActorsForKey(Key);
    const FTrackedComponent& Ref = State->TrackedComponents.FindChecked(Key);
    if (!Ref.bRuntime)
        return -3;
    if (USceneComponent* Scene = Cast<USceneComponent>(Component))
    {
        if (Scene == Scene->GetOwner()->GetRootComponent())
            return -4;
        for (const USceneComponent* Child : Scene->GetAttachChildren())
        {
            // The editor camera's frustum and preview mesh are destroyed by the component itself.
            if (IsValid(Child) && !Child->IsEditorOnly())
                return -4;
        }
    }
    State->Actors.FindChecked(Ref.ActorKey).Components.Remove(FObjectKey(Component));
    State->TrackedComponents.Remove(Key);
    Component->DestroyComponent();
    return 0;
}

int32 CDECL FindSceneComponent(uint64 ActorKey, const TCHAR* Name, int32 Length, uint64* Out)
{
    if (!IsInGameThread() || !Out || Length < 0 || Length >= NAME_SIZE || (Length && !Name))
        return -2;
    *Out = 0;
    AActor* Actor = ResolveActor(ActorKey);
    if (!Actor)
        return -1;

    USceneComponent* Component = nullptr;
    if (Length == 0)
        Component = Actor->GetRootComponent();
    else
    {
        const FStringView Requested(Name, Length);
        int32 NullIndex;
        if (Requested.FindChar(0, NullIndex))
            return -2;
        for (USceneComponent* Candidate : TInlineComponentArray<USceneComponent*>(Actor))
        {
            if (IsValid(Candidate) && Requested.Equals(Candidate->GetName(), OrbitNative::ReflectedNameCase))
            {
                Component = Candidate;
                break;
            }
        }
    }
    if (!IsValid(Component) || Component->IsBeingDestroyed() || Component->GetOwner() != Actor)
        return 0;
    return FindOrTrackComponent(ActorKey, Component, Out);
}

int32 CDECL FindNamedComponent(uint64 ActorKey, const TCHAR* Name, int32 Length, uint64* Out)
{
    int32 NullIndex;
    if (!IsInGameThread() || !Out || !Name || Length <= 0 || Length >= NAME_SIZE ||
        FStringView(Name, Length).FindChar(0, NullIndex))
        return -2;
    *Out = 0;
    AActor* Actor = ResolveActor(ActorKey);
    if (!Actor)
        return -1;
    const FName Id(Length, Name, FNAME_Find);
    if (Id.IsNone())
        return 0;
    // Re-resolve after SCS reconstruction. The actor index reuses live handles by object identity.
    UActorComponent* Found = nullptr;
    for (UActorComponent* Candidate : Actor->GetComponents())
    {
        if (!IsValid(Candidate) || Candidate->GetFName() != Id || Candidate->IsBeingDestroyed() ||
            Candidate->GetOwner() != Actor || !FStringView(Name, Length).Equals(Candidate->GetName(), ReflectedNameCase))
            continue;
        if (Found)
            return -4;
        Found = Candidate;
    }
    return Found ? FindOrTrackComponent(ActorKey, Found, Out) : 0;
}

int32 CDECL ComponentIsValid(uint64 Key, uint8* Out)
{
    if (!IsInGameThread() || !Out)
        return -2;
    *Out = ResolveActorComponent(Key) ? 1 : 0;
    return 0;
}

int32 CDECL GetComponentName(uint64 Key, TCHAR* Out, int32 Capacity)
{
    return CopyObjectName(ResolveActorComponent(Key), Out, Capacity);
}
} // namespace OrbitNative

#if WITH_EDITOR
UClass* FOrbitBridge::FindAssetReferenceClass(const FString& Type)
{
    // Keep editor soft pins on the same whitelist as managed asset loads.
    static const TMap<FString, UClass*> Assets = []
    {
        TMap<FString, UClass*> Result;
        using namespace OrbitNative;
        for (uint8 Index = 1; Index < static_cast<uint8>(EOrbitObjectKind::ManagedObject); ++Index)
            if (UClass* Asset = ResolveAssetClass(static_cast<EOrbitObjectKind>(Index)))
                Result.Add(TEXT("U") + Asset->GetName(), Asset);
        return Result;
    }();
    return Assets.FindRef(Type);
}
#endif
