#pragma once

#include "CoreMinimal.h"

class AActor;
class USceneComponent;
class UWorld;

namespace OrbitNative
{
struct FOrbitVector
{
    double X;
    double Y;
    double Z;
};

bool MountActors(UWorld* World, uint32 Mount);
void UnmountActors();
FVector ToVector(const FOrbitVector& Value);
FOrbitVector FromVector(const FVector& Value);
AActor* ResolveActor(uint64 Key);
USceneComponent* ResolveSceneComponent(uint64 Key);
uint64 FindActorKey(AActor* Actor);
int32 CDECL SpawnTargetPoint(uint32 Mount, const FOrbitVector* Position, uint64* Out);
int32 CDECL ActorIsValid(uint64 Key, uint8* Out);
int32 CDECL DestroyActor(uint64 Key);
int32 CDECL LoadActorClass(uint32 Mount, const TCHAR* Path, int32 Length, uint64* Out);
int32 CDECL SpawnActor(uint64 ClassKey, const FOrbitVector* Position, uint64* Out);
int32 CDECL FindSceneComponent(uint64 ActorKey, const TCHAR* Name, int32 Length, uint64* Out);
int32 CDECL ComponentIsValid(uint64 Key, uint8* Out);
} // namespace OrbitNative
