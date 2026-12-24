#include "OrbitQueries.h"

#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"
#include "EngineUtils.h"

namespace OrbitNative
{
static_assert(sizeof(FOrbitHit) == 128 && sizeof(FOrbitQuery) == 120);

int32 CDECL FindActorByTag(uint32 Mount, const TCHAR* Text, int32 Length, uint64* Out)
{
    UWorld* World = ResolveWorld(Mount);
    if (!World)
        return -1;
    int32 Index;
    if (!Out || !Text || Length <= 0 || Length >= NAME_SIZE || FStringView(Text, Length).FindChar(0, Index))
        return -2;
    *Out = 0;
    const FName Tag(Length, Text, FNAME_Find);
    if (!Tag.IsNone())
    {
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            if (It->ActorHasTag(Tag) && !It->IsActorBeingDestroyed())
            {
                *Out = BorrowActor(*It);
                return *Out ? 0 : -1;
            }
        }
    }
    return 0;
}

int32 CopyHit(const FHitResult& Hit, FOrbitHit* Out)
{
    *Out = {};
    Out->Location = FromVector(Hit.Location);
    Out->ImpactPoint = FromVector(Hit.ImpactPoint);
    Out->Normal = FromVector(Hit.Normal);
    Out->ImpactNormal = FromVector(Hit.ImpactNormal);
    Out->Distance = Hit.Distance;
    Out->Time = Hit.Time;
    Out->BlockingHit = Hit.bBlockingHit;
    Out->StartPenetrating = Hit.bStartPenetrating;
    if (!Hit.bBlockingHit)
        return 0;

    // World geometry can block a trace without either reference. A component's owner may
    // also differ from the hit actor, so register the owner before tracking the component.
    UPrimitiveComponent* Component = Hit.GetComponent();
    AActor* Actor = Hit.GetActor();
    Out->Actor = BorrowActor(Actor);
    if (IsValid(Component) && !Component->IsBeingDestroyed())
    {
        AActor* Owner = Component->GetOwner();
        if (Owner == Actor ? Out->Actor : BorrowActor(Owner))
            return TrackActorComponent(Component, &Out->Component);
    }
    return 0;
}

int32 CDECL QueryCollision(uint32 Mount, const FOrbitQuery* Query, FOrbitHit* Out)
{
    UWorld* World = ResolveWorld(Mount);
    if (!World)
        return -1;
    if (!Query || !Out || Query->Channel < ECC_WorldStatic || Query->Channel > ECC_Destructible)
        return -2;
    *Out = {};
    AActor* Ignored = Query->IgnoredActor ? ResolveActor(Query->IgnoredActor) : nullptr;
    if (Query->IgnoredActor && !Ignored)
        return -1;
    FCollisionQueryParams Params(SCENE_QUERY_STAT(OrbitCollision), Query->TraceComplex != 0, Ignored);
    if (Query->IgnoredComponent)
    {
        UPrimitiveComponent* Component = ResolvePrimitiveComponent(Query->IgnoredComponent);
        if (!Component)
            return -1;
        Params.AddIgnoredComponent(Component);
    }

    const auto Channel = static_cast<ECollisionChannel>(Query->Channel);
    const FVector Start = ToVector(Query->Start);
    const FVector End = ToVector(Query->End);
    if (Start.ContainsNaN() || End.ContainsNaN())
        return -2;
    FHitResult Hit;
    using EKind = FOrbitQuery::EKind;
    if (Query->Kind == EKind::Line)
        return World->LineTraceSingleByChannel(Hit, Start, End, Channel, Params) ? CopyHit(Hit, Out) : 0;

    const FVector Half = ToVector(Query->HalfExtent);
    const FOrbitVector& R = Query->Rotation;
    const FRotator Rotation(R.X, R.Y, R.Z);
    if (Half.ContainsNaN() || Half.GetMin() <= 0 || Half.GetMax() > MAX_flt || Rotation.ContainsNaN())
        return -2;
    const FCollisionShape Shape = FCollisionShape::MakeBox(Half);
    if (Query->Kind == EKind::OverlapBox)
    {
        Out->BlockingHit = World->OverlapBlockingTestByChannel(Start, Rotation.Quaternion(), Channel, Shape, Params);
        return 0;
    }
    if (Query->Kind != EKind::SweepBox)
        return -2;
    return World->SweepSingleByChannel(Hit, Start, End, Rotation.Quaternion(), Channel, Shape, Params)
               ? CopyHit(Hit, Out) : 0;
}
} // namespace OrbitNative
