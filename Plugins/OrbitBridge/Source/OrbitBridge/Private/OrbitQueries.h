#pragma once

#include "OrbitActors.h"

struct FHitResult;

namespace OrbitNative
{
// Wire layouts shared with WorldQueries.cs. Never pass FHitResult or UObject pointers to managed code.
struct FOrbitHit
{
    uint64 Actor;
    uint64 Component;
    FOrbitVector Location;
    FOrbitVector ImpactPoint;
    FOrbitVector Normal;
    FOrbitVector ImpactNormal;
    float Distance;
    float Time;
    uint32 BlockingHit;
    uint32 StartPenetrating;
};

struct FOrbitQuery
{
    FOrbitVector Start;
    FOrbitVector End;
    FOrbitVector HalfExtent;
    FOrbitVector Rotation;
    uint64 IgnoredActor;
    uint64 IgnoredComponent;
    int32 Channel;
    uint8 TraceComplex;
    enum class EKind : uint8 { Line, SweepBox, OverlapBox } Kind;
};

int32 CopyHit(const FHitResult& Hit, FOrbitHit* Out);
int32 CDECL QueryCollision(uint32 Mount, const FOrbitQuery* Query, FOrbitHit* Out);
int32 CDECL FindActorByTag(uint32 Mount, const TCHAR* Text, int32 Length, uint64* Out);
} // namespace OrbitNative
