#include "PowerLab.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/Material.h"
#include "Engine/World.h"
#include "PhysicsEngine/PhysicsHandleComponent.h"

namespace LabPaint
{
const FLinearColor Ink(.018f, .032f, .047f), Dark(.045f, .085f, .11f), White(.78f, .82f, .81f);
const FLinearColor Steel(.29f, .39f, .43f), Orange(1, .22f, .018f), Idle(.25f, .35f, .39f);
} // namespace LabPaint

template <class T> T *APowerLab::Element(USceneComponent *Parent, FVector Offset)
{
    auto *C = NewObject<T>(this, NAME_None, RF_Transient);
    C->ComponentTags.Add(TEXT("FacilityPart"));
    C->SetupAttachment(Parent);
    C->SetRelativeLocation(Offset);
    C->SetMobility(EComponentMobility::Movable);
    return C;
}

UMaterialInstanceDynamic *APowerLab::Finish(FLinearColor Color, float Glow)
{
    const FString Key = Color.ToFColor(false).ToHex() + FString::Printf(TEXT(":%0.3f"), Glow);
    if (const auto *Found = Palette.Find(Key))
        return *Found;
    auto *M = UMaterialInstanceDynamic::Create(Surface, this);
    M->SetVectorParameterValue(TEXT("Tint"), Color);
    M->SetVectorParameterValue(TEXT("Emission"), Color * (0.31f + Glow));
    M->SetScalarParameterValue(TEXT("Roughness"), .56f);
    Palette.Add(Key, M);
    return M;
}

void APowerLab::Shape(bool bCylinder, FVector P, FVector Size, FLinearColor Color, bool Solid, float Glow,
                      FRotator Rotation)
{
    UMaterialInstanceDynamic *Mat = Finish(Color, Glow);
    const FString Key = Mat->GetName() + (bCylinder ? TEXT("C") : TEXT("B")) + (Solid ? TEXT("1") : TEXT("0"));
    auto *&Batch = Batches.FindOrAdd(Key);
    if (!Batch)
    {
        Batch = Element<UInstancedStaticMeshComponent>(RootComponent, FVector::ZeroVector);
        Batch->SetStaticMesh(bCylinder ? UnitCylinder : UnitCube);
        Batch->SetMaterial(0, Mat);
        Batch->SetCollisionProfileName(Solid ? TEXT("BlockAll") : TEXT("NoCollision"));
        Batch->SetGenerateOverlapEvents(false);
        Batch->SetCastShadow(Solid);
        Batch->SetCanEverAffectNavigation(false);
    }
    Batch->AddInstance(FTransform(Rotation, P, Size / 100.0));
}

void APowerLab::Box(FVector P, FVector Size, FLinearColor Color, bool Solid, float Glow, FRotator Rotation)
{
    Shape(false, P, Size, Color, Solid, Glow, Rotation);
}
void APowerLab::Cyl(FVector P, FVector Size, FLinearColor Color, bool Solid, float Glow, FRotator Rotation)
{
    Shape(true, P, Size, Color, Solid, Glow, Rotation);
}
void APowerLab::Label(FVector P, float Yaw, const FString &Text, float Height, FLinearColor Color)
{
    auto *T = Element<UTextRenderComponent>(RootComponent, P);
    T->SetRelativeRotation(FRotator(0, Yaw, 0));
    T->SetText(FText::FromString(Text));
    T->SetHorizontalAlignment(EHTA_Center);
    T->SetVerticalAlignment(EVRTA_TextCenter);
    T->SetWorldSize(Height);
    T->SetTextRenderColor(Color.ToFColor(true));
    T->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    T->SetCastShadow(false);
    T->RegisterComponent();
}
void APowerLab::Light(FVector P, FLinearColor Color, float Intensity, float Radius)
{
    auto *L = Element<UPointLightComponent>(RootComponent, P);
    L->bUseInverseSquaredFalloff = false;
    L->LightFalloffExponent = 5.f;
    L->SetLightColor(Color);
    L->SetAttenuationRadius(Radius);
    L->SetIntensity(Intensity * LightScale);
    // A few shadowed key lights anchor the interactive props without shadowing every accent.
    const bool bKey = FMath::IsNearlyEqual(P.X, 1880.) || FMath::IsNearlyEqual(P.X, 3200.) ||
                      FMath::IsNearlyEqual(P.X, 3750.) || FMath::IsNearlyEqual(P.X, 470.);
    L->SetCastShadows(bKey);
    L->RegisterComponent();
}
USceneComponent *APowerLab::Pivot(FVector P, FRotator Rotation)
{
    auto *Root = Element<USceneComponent>(RootComponent, P);
    Root->SetRelativeRotation(Rotation);
    Root->RegisterComponent();
    return Root;
}
UStaticMeshComponent *APowerLab::Part(USceneComponent *Parent, FVector P, FVector Size, FLinearColor Color,
                                      bool Solid, float Glow, FRotator Rotation, bool bCylinder)
{
    auto *C = Element<UStaticMeshComponent>(Parent, P);
    C->SetStaticMesh(bCylinder ? UnitCylinder : UnitCube);
    C->SetMaterial(0, Finish(Color, Glow));
    C->SetCollisionProfileName(Solid ? TEXT("BlockAllDynamic") : TEXT("NoCollision"));
    C->SetRelativeScale3D(Size / 100.0);
    C->SetRelativeRotation(Rotation);
    C->SetGenerateOverlapEvents(false);
    C->SetCastShadow(Solid);
    C->SetCanEverAffectNavigation(false);
    C->RegisterComponent();
    return C;
}

void APowerLab::BuildArchitecture()
{
#include "Architecture.inl"
}

void APowerLab::BuildGate(int32 I, FVector Base)
{
    using namespace LabPaint;
    const bool Grid = I == 3;
    auto &Gate = Gates[I];
    Gate = FGate{};
    Gate.Base = Base;
    const FRotator R(0, Grid ? 90 : 0, 0);
    Gate.Root = Pivot(Base, R);
    auto *Door = Gate.Root;
    const float Span = Grid ? 200 : 240;
    auto *Leaf = Part(Door, {0, 0, 130}, {10, Span, 260}, Steel, true);
    Leaf->SetVisibility(!Grid);
    if (Grid)
        Leaf->SetCastShadow(false);
    if (Grid)
    {
        for (int K = -4; K <= 4; ++K)
            Part(Door, {0, K * 22., 130}, {9, 6, 258}, Dark);
        for (int Z : {8, 224, 250})
            Part(Door, {0, 0, double(Z)}, {11, 200, 12}, Steel);
    }
    else
    {
        for (int S : {-1, 1})
        {
            Part(Door, {-5.5, S * 58., 142}, {1.5, 112, 211}, White);
            Part(Door, {-6, S * 72., 70}, {2, 76, 10}, Dark);
            Part(Door, {-6, S * 104., 146}, {2, 6, 114}, Steel);
            Part(Door, {-6, S * 105., 42}, {2, 10, 5}, Orange);
        }
        Part(Door, {-6, 0, 20}, {2, 240, 22}, Ink);
        Part(Door, {-6.2, 0, 152}, {2, 4, 195}, Ink);
        for (int S : {-1, 1})
            Part(Door, {-6.5, S * 12., 132}, {1, 9, 40}, Dark);
    }
    Indicators[I].Add(Part(Door, {-6.4, 0, 6}, {1, Span - 8, 4}, Idle));
    auto *Sign = Pivot(Base + R.RotateVector(FVector(-16, 0, 303)), R);
    for (int S : {-1, 1})
        Indicators[I].Add(Part(Sign, {0, S * 72., 0}, {2, 56, 4}, Idle));
    if (I == 0)
    {
        for (int Z : {-9, 9})
            for (int S : {-1, 1})
                Indicators[I].Add(
                    Part(Sign, {0, 10. * S, double(Z)}, {3, 25, 6}, White, false, 1, FRotator(0, 0, 35 * S)));
    }
    else if (I == 2)
    {
        for (int S : {-1, 1})
        {
            Indicators[I].Add(Part(Sign, {0, 16. * S, 0}, {2, 5, 37}, Idle));
            Indicators[I].Add(Part(Sign, {0, 0, 16. * S}, {2, 32, 5}, Idle));
        }
    }
    else
    {
        Indicators[I].Add(Part(Sign, {0, 0, 0}, {38, 38, 2}, Orange, false, 1, FRotator(90, 0, 0), true));
        Part(Sign, {-2, 0, 0}, {23, 23, 2}, Ink, false, 0, FRotator(90, 0, 0), true);
    }
}

void APowerLab::BuildSwitch(int32 I, FVector P)
{
    using namespace LabPaint;
    const FRotator R(0, I ? 90 : 0, 0);
    auto *Post = Pivot(P, R);
    if (!I)
    {
        Part(Post, {10, 0, -112}, {57, 74, 7}, Ink, true);
        Part(Post, {12, 0, -68}, {28, 38, 90}, Dark, true);
        Part(Post, {-3, 0, -69}, {3, 10, 70}, Orange);
        Part(Post, {12, 0, -20}, {40, 54, 12}, Steel);
    }
    Part(Post, {8, 0, 0}, {18, 54, 55}, White, true);
    Part(Post, {-2, 0, 0}, {4, 47, 47}, Ink);
    Part(Post, {-6, 0, 0}, {39, 39, 5}, Steel, false, 0, FRotator(90, 0, 0), true);
    Caps[I] = Element<USceneComponent>(Post, {-10, 0, 0});
    Caps[I]->RegisterComponent();
    Indicators[I ? 3 : 1].Add(Part(Caps[I], {0, 0, 0}, {32, 32, 7}, Orange, false, .55f, FRotator(90, 0, 0), true));
    Part(Caps[I], {-4, 0, 0}, {18, 18, 2}, White, false, .8f, FRotator(90, 0, 0), true);
    Part(Caps[I], {-5, 0, 0}, {12, 12, 2}, Ink, false, 0, FRotator(90, 0, 0), true);
    Buttons[I] = Element<UBoxComponent>(Post, {-9, 0, 0});
    Buttons[I]->SetBoxExtent({8, 25, 25});
    Buttons[I]->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Buttons[I]->SetCollisionResponseToAllChannels(ECR_Ignore);
    Buttons[I]->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Buttons[I]->RegisterComponent();
}

void APowerLab::Cable(int32 I, FVector A, FVector B)
{
    using namespace LabPaint;
    const FVector Size = (B - A).GetAbs();
    const int32 Segments = FMath::Max(1, FMath::RoundToInt(Size.Size() / 37.));
    const FVector Cross = FVector::OneVector - Size.GetSafeNormal();
    const FVector Thick = Cross * FVector(10, 10, .6f);
    Box((A + B) * .5, Size + Thick, Ink);
    for (int32 K = 0; K < Segments; ++K)
    {
        const FVector Pos = FMath::Lerp(A, B, (K + .5) / Segments);
        Cables[I].Add(Part(RootComponent, Pos, Size * (.86 / Segments) + Thick * FVector(.65f, .65f, 1.6), Idle));
    }
}

void APowerLab::BuildCrate()
{
    using namespace LabPaint;
    Cube = Part(RootComponent, {3750, 450, 41}, {80, 80, 80}, Orange, true);
    Cube->SetCollisionProfileName(TEXT("PhysicsActor"));
    Cube->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    Cube->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
    Cube->SetLinearDamping(.8f);
    Cube->SetAngularDamping(4.f);
    Cube->BodyInstance.bLockXRotation = true;
    Cube->BodyInstance.bLockYRotation = true;
    Cube->BodyInstance.bLockZRotation = true;
    Cube->BodyInstance.SetDOFLock(EDOFMode::SixDOF);
    for (int Axis = 0; Axis < 3; ++Axis)
        for (int Face : {-1, 1})
        {
            const int H = (Axis + 1) % 3, V = (Axis + 2) % 3;
            const auto Decor = [&](double X, double Y, double D, double W, double T, FLinearColor Paint,
                                   float Power = 0.f) {
                FVector Pos(0), Dims(0);
                Pos[Axis] = Face * D;
                Pos[H] = X;
                Pos[V] = Y;
                Dims[Axis] = 1.4;
                Dims[H] = W;
                Dims[V] = T;
                Part(Cube, Pos, Dims, Paint, false, Power);
            };
            Decor(0, 0, 50, 80, 80, Ink);
            Decor(0, 0, 51, 67, 67, Steel);
            for (int S : {-1, 1})
            {
                Decor(S * 29, 0, 52, 4, 65, White);
                Decor(0, S * 29, 52, 65, 4, White);
            }
            Decor(0, 0, 52, 42, 10, Orange, .75f);
            Decor(0, 0, 52, 10, 42, Orange, .75f);
            for (int S : {-1, 1})
                for (int L : {-1, 1})
                    Decor(S * 43, L * 43, 51, 14, 14, Dark);
        }
}

void APowerLab::BuildDevices()
{
    using namespace LabPaint;
    BuildGate(0, {1200, 0, 0});
    BuildGate(1, {2500, 0, 0});
    BuildGate(2, {4200, 0, 0});
    BuildGate(3, {3750, 300, 0});
    BuildSwitch(0, {2100, -250, 115});
    BuildSwitch(1, {3600, 285, 115});
    Cable(0, {2100, -250, 1}, {2100, -100, 1});
    Cable(0, {2100, -100, 1}, {2484, -100, 1});
    Cable(1, {3600, 265, 1}, {3660, 265, 1});
    Cable(1, {3660, 265, 1}, {3660, 299, 1});
    Cable(2, {3300, -117, 1}, {4184, -117, 1});
    Pad = Pivot({3200, 0, 3.8});
    Part(Pad, {0, 0, -2}, {200, 300, 4}, Ink);
    Part(Pad, {0, 0, 0}, {184, 285, 1}, Steel);
    for (int S : {-1, 1})
    {
        Indicators[2].Add(Part(Pad, {S * 96., 0, .4}, {5, 289, .7}, Idle));
        Indicators[2].Add(Part(Pad, {0, 146. * S, .4}, {195, 5, .7}, Idle));
        for (int K : {-1, 1})
        {
            Corners.Add(Part(Pad, {S * 45., K * 34., .9}, {5, 27, .5}, Orange));
            Corners.Add(Part(Pad, {S * 34., K * 45., .9}, {27, 5, .5}, Orange));
        }
        for (int K = -2; K <= 2; ++K)
            Part(Pad, {K * 14., S * 113., 1}, {8, 27, .6}, White, false, 0, FRotator(0, 23, 0));
    }
    BuildCrate();
}

void APowerLab::Generate()
{
    TInlineComponentArray<USceneComponent *> Existing(this);
    for (auto *C : Existing)
        if (IsValid(C) && C->ComponentHasTag(TEXT("FacilityPart")))
            C->DestroyComponent();
    Batches.Reset();
    Palette.Reset();
    for (auto &Group : Indicators)
        Group.Reset();
    for (auto &Group : Cables)
        Group.Reset();
    Corners.Reset();
    UnitCube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    UnitCylinder = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    Surface = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/PowerShift/M_Facility.M_Facility"));
    if (!Surface)
        Surface = UMaterial::GetDefaultMaterial(MD_Surface);
    BuildArchitecture();
    BuildDevices();
    for (auto &It : Batches)
        It.Value->RegisterComponent();
}
void APowerLab::OnConstruction(const FTransform &Transform)
{
    Super::OnConstruction(Transform);
#if WITH_EDITOR
    if (GetWorld() && !GetWorld()->IsGameWorld() && !IsRunningCommandlet())
        Generate();
#endif
}
