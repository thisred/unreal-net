#pragma once

#include "CoreMinimal.h"

class AActor;
class UActorComponent;
class UPrimitiveComponent;
class USceneComponent;
class UWorld;
struct FOrbitCallFrame;

namespace OrbitNative
{
// Cooked builds can share one display spelling for every case variant of an FName.
// Preserve exact editor validation, but compare reflected names as UE stores them.
inline constexpr ESearchCase::Type ReflectedNameCase =
    WITH_CASE_PRESERVING_NAME ? ESearchCase::CaseSensitive : ESearchCase::IgnoreCase;

enum class EManagedFactory { Actor, Object, Component, ClassReference };
// Only native engine entry points select a world. Once inside a managed callback,
// an argument carrying another world's mount must fail instead of switching context.
class FOrbitMountScope
{
  public:
    explicit FOrbitMountScope(uint32 Id) : Mount(Id), Previous(Top) { Top = this; }
    ~FOrbitMountScope();
    FOrbitMountScope(const FOrbitMountScope&) = delete;
    FOrbitMountScope& operator=(const FOrbitMountScope&) = delete;
    static uint32 Current() { return Top ? Top->Mount : 0; }
    static bool Allows(uint32 Id) { return !Top || Top->Mount == Id; }
    static bool DeferStop(uint32 Id);

  private:
    static inline FOrbitMountScope* Top = nullptr;
    uint32 Mount;
    FOrbitMountScope* Previous;
    bool bStopAtExit = false;
};

UClass* ResolveManagedFactory(EManagedFactory Kind, const FString& Name);
UClass* ResolveClassValue(const FString& Path);
bool IsClassValue(const UClass* Base, const UClass* Value);

using FOrbitScriptSink = int32(CDECL*)(uint32 Mount, uint64 OwnerKey, uint32 ScriptId, int32 Operation,
                                       const TCHAR* Text, int32 Length, float Delta, int32 Value,
                                       void* FrameOrErrorBuffer);

enum class EScriptOperation : int32
{
    ReadFailure = -4,
    CallFrame = -2,
    TakeDamage = -1,
    Begin = 0,
    Tick = 1,
    End = 2,
    Event = 3,
    FirstFunction = 4
};

int32 CDECL SetScriptSink(uint32 Mount, FOrbitScriptSink Sink);
int32 CDECL ReadScriptValue(uint64 OwnerKey, uint32 ScriptId, int32 Slot, uint64* Out);
int32 CDECL WriteScriptValue(uint64 OwnerKey, uint32 ScriptId, int32 Slot, uint32 Bits);
int32 CDECL TransferScriptValue(uint64 OwnerKey, uint32 ScriptId, int32 Slot, int32 Kind, void* Data, int32 Count,
                                uint8 Write);
int32 CDECL InvokeScriptEvent(uint64 OwnerKey, uint32 ScriptId, int32 Slot, int32 Argument, int32* Out);
int32 CDECL CallParentDamage(uint64 ActorKey, uint32 ScriptId, float Amount, float* Out);
FOrbitCallFrame* CDECL NewScriptFrame();
void CDECL DeleteScriptFrame(FOrbitCallFrame* Frame);
int32 CDECL TransferScriptArgument(FOrbitCallFrame* Frame, int32 Index, int32 Kind, void* Data, int32 Count,
                                   uint8 Write);
int32 CDECL InvokeScriptFrame(uint64 OwnerKey, uint32 ScriptId, int32 Slot, FOrbitCallFrame* Frame);
int32 CDECL BlueprintMember(uint64 Key, int32 TargetKind, const TCHAR* ClassPath, int32 PathLength,
                            int32 Op, const TCHAR* Name, int32 NameLength, const uint8* Kinds, int32 Count,
                            FOrbitCallFrame* Frame, const TCHAR* Constraints, int32 ConstraintLength);
int32 DispatchScript(uint64 OwnerKey, uint32 ScriptId, EScriptOperation Operation, const FString* Text, float Delta,
                     int32 Value, FOrbitCallFrame* Frame = nullptr, int32* Status = nullptr);

struct FOrbitVector
{
    double X;
    double Y;
    double Z;
};

bool MountActors(UWorld* World, uint32 Mount);
void UnmountActors(uint32 Mount);
UWorld* ResolveWorld(uint32 Mount);
bool HasMultipleOrbitWorlds();
uint64 BorrowActor(AActor* Actor);
FVector ToVector(const FOrbitVector& Value);
FOrbitVector FromVector(const FVector& Value);
AActor* ResolveActor(uint64 Key);
bool OwnsActor(uint64 Key);
UActorComponent* ResolveActorComponent(uint64 Key);
USceneComponent* ResolveSceneComponent(uint64 Key);
UPrimitiveComponent* ResolvePrimitiveComponent(uint64 Key);
int32 TrackActorComponent(UActorComponent* Component, uint64* Out);
int32 TrackSceneComponent(USceneComponent* Component, uint64* Out);
UObject* ResolveTrackedObject(uint64 Key);
int32 TrackObject(UObject* Object, uint64* Out);
int32 CDECL SweepManagedObjects(uint32 Mount, const uint64* Keys, uint8* Alive, int32 Count);
int32 CDECL ObjectKind(uint64 Key, uint8* Out);
int32 CDECL NetworkSubobject(uint64 OwnerKey, const TCHAR* Type, int32 Length, uint64* Key);
int32 CDECL NewManagedObject(uint32 Mount, const TCHAR* ManagedType, int32 Length, uint64* Out);
int32 CDECL BindAnimation(uint64 Key, const TCHAR* Type, int32 Length, uint64* Out);
int32 CDECL CreateMoveSequence(uint32 Mount, int32 Count, float WaitSeconds, int32 Pathfinding, uint64* Tree, uint64* Board);
int32 CDECL ProjectNavigation(uint32 Mount, const FVector* Point, const FVector* Extent, FVector* Out);
int32 CDECL InsertBehaviorTask(uint64 TreeKey, const TCHAR* Type, int32 Length);
int32 CDECL Perception(uint64 Key, int32 Action, uint64 Target, float A, float B);
int32 CDECL AbilityAttribute(uint64 Component, int32 Action, const TCHAR* Type, int32 Length,
                              const TCHAR* Field, int32 FieldLength, float* Value);
int32 CDECL AbilityCommand(uint64 Component, int32 Action, const TCHAR* Type, int32 Length, const TCHAR* Tag, int32 TagLength);
int32 CDECL PrimaryAssetPath(uint32 Mount, const TCHAR* Type, int32 TypeLength, const TCHAR* Name, int32 NameLength, TCHAR* Out, int32 Capacity);
int32 CDECL BeginPrimaryAsset(uint32 Mount, uint8 Kind, const TCHAR* Path, int32 Length, uint64* Out);
int32 CDECL LatentAction(uint32 Mount, int32 Operation, uint64* Key);
int32 CDECL BindViewField(uint64 ModelKey, uint64 WidgetKey, const TCHAR* Field, int32 Length, int32 Bind);
int32 CDECL ManagedWidget(uint64 Key, int32 Op, const TCHAR* Text, int32 Count, TCHAR* Buffer, int32 Capacity,
                          uint64* Out);
int32 CDECL ReadManagedObjectType(uint64 Key, TCHAR* Out, int32 Capacity);
int32 CDECL AddManagedComponent(uint64 ActorKey, const TCHAR* ManagedType, int32 Length, uint64* Out);
int32 CDECL GetObjectName(uint64 Key, TCHAR* Out, int32 Capacity);
int32 CDECL LoadAsset(uint32 Mount, uint8 Kind, const TCHAR* Path, int32 Length, uint64* Out);
int32 CDECL ReadDataTable(uint64 Key, const TCHAR* Type, int32 TypeLength, const TCHAR* Name, int32 NameLength,
                          uint8* Data, int32 Capacity);
int32 CDECL BeginLoadAsset(uint32 Mount, uint8 Kind, const TCHAR* Path, int32 Length, uint64* Out);
int32 CDECL PollLoadAsset(uint64 Request, uint64* Out);
int32 CDECL ReleaseLoadAsset(uint64 Request);
int32 PendingAssetCount(uint32 Mount);
uint64 FindActorKey(AActor* Actor);
uint64 RegisterScriptActor(AActor* Actor, uint32 AttemptedMount);
int32 CDECL GetActorLocations(uint32 Mount, const uint64* Keys, int32 Count, FOrbitVector* Out);
int32 CDECL SpawnTargetPoint(uint32 Mount, const FOrbitVector* Position, uint64* Out);
int32 CDECL ActorIsValid(uint64 Key, uint8* Out);
int32 CDECL DestroyActor(uint64 Key);
int32 CDECL LoadActorClass(uint32 Mount, const TCHAR* Path, int32 Length, uint64* Out);
int32 CDECL ReadActorClassProperty(uint64 Owner, const TCHAR* Name, int32 Length, const TCHAR* Base, int32 BaseLength,
                                   uint64* Out, TCHAR* Path, int32 Capacity);
int32 CDECL SpawnActor(uint64 ClassKey, const FOrbitVector* Position, uint64* Out);
int32 AddRuntimeComponent(uint64 ActorKey, UClass* ComponentClass, const TCHAR* Name, int32 Length, uint64* Out);
int32 CDECL DestroyComponent(uint64 Key);
int32 CDECL FindSceneComponent(uint64 ActorKey, const TCHAR* Name, int32 Length, uint64* Out);
int32 CDECL FindNamedComponent(uint64 ActorKey, const TCHAR* Name, int32 Length, uint64* Out);
int32 CDECL ComponentIsValid(uint64 Key, uint8* Out);
int32 CDECL GetComponentName(uint64 Key, TCHAR* Out, int32 Capacity);
} // namespace OrbitNative
