#include "PowerLab.h"
#include "LabSignals.h"
#include "ShiftPlayer.h"
#include "ShiftHUD.h"
#include "Camera/CameraComponent.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PhysicsEngine/PhysicsHandleComponent.h"
#include "Sound/SoundBase.h"
#if POWER_MANAGED
#include "OrbitScriptTypes.h"
using AActiveRules = APowerRules;
using AActiveGate = APowerGate;
#else
#include "NativeRules.h"
#include "NativeGate.h"
using AActiveGate = ANativeGate;
using AActiveRules = ANativeRules;
#endif

AShiftGameMode::AShiftGameMode()
{
    DefaultPawnClass = AShiftPlayer::StaticClass();
    HUDClass = AShiftHUD::StaticClass();
}
void AShiftGameMode::StartPlay()
{
    if (!TActorIterator<APowerLab>(GetWorld()))
        GetWorld()->SpawnActor<APowerLab>();
    Super::StartPlay();
}
APowerLab::APowerLab()
{
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Facility"));
    Handle = CreateDefaultSubobject<UPhysicsHandleComponent>(TEXT("CarryHandle"));
    Handle->SetLinearStiffness(32000);
    Handle->SetLinearDamping(1300);
    Handle->SetAngularStiffness(12000);
    Handle->SetAngularDamping(700);
    Handle->SetInterpolationSpeed(18);
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
}

void APowerLab::BeginPlay()
{
    Super::BeginPlay();
    Generate();
    Cube->SetSimulatePhysics(true);
    Cube->SetMassOverrideInKg(NAME_None, 12.f);
    Cube->SetUseCCD(true);
    for (const FName Key : {FName("GateUp"), FName("GateDown"), FName("Switch"), FName("PlateOn"),
                            FName("PlateOff"), FName("Land"), FName("Grab"), FName("Complete")})
    {
        const FString Path =
            FString::Printf(TEXT("/Game/PowerShift/Audio/%s.%s"), *Key.ToString(), *Key.ToString());
        if (auto *Clip = LoadObject<USoundBase>(nullptr, *Path))
            Samples.Add(Key, Clip);
    }
    Logic = GetWorld()->SpawnActor<AActiveRules>(RulesClass && RulesClass->IsChildOf(AActiveRules::StaticClass())
                                                     ? RulesClass.Get()
                                                     : AActiveRules::StaticClass());
    for (int I = 0; I < 4; ++I)
    {
        auto &Gate = Gates[I];
        auto *Motor = GetWorld()->SpawnActor<AActiveGate>(
            GateClass && GateClass->IsChildOf(AActiveGate::StaticClass()) ? GateClass.Get()
                                                                          : AActiveGate::StaticClass(),
            Gate.Base, FRotator::ZeroRotator);
        if (I == 2)
            Motor->OpenSeconds = .40f;
        Gate.Motor = Motor;
        Gate.Root->AttachToComponent(Motor->GetRootComponent(), FAttachmentTransformRules::KeepWorldTransform);
    }
    bReplay = FParse::Param(FCommandLine::Get(), TEXT("ShiftTest"));
    UE_LOG(LogTemp, Display, TEXT("SHIFT READY %s, %d sounds, %d batches, BoxSim=%d"), *GetNameSafe(Logic),
           Samples.Num(), Batches.Num(), Cube->IsSimulatingPhysics());
}

void APowerLab::Sound(FName Name, float Pitch)
{
    if (auto *Clip = Samples.Find(Name))
        UGameplayStatics::PlaySound2D(this, *Clip, .63f, Pitch);
}

void APowerLab::RespawnCrate()
{
    Handle->ReleaseComponent();
    Cube->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
    Cube->SetWorldLocationAndRotation({3750, 450, 41}, FRotator::ZeroRotator, false, nullptr,
                                      ETeleportType::TeleportPhysics);
    Cube->SetPhysicsLinearVelocity(FVector::ZeroVector);
    Cube->SetPhysicsAngularVelocityInDegrees(FVector::ZeroVector);
    Cube->WakeAllRigidBodies();
    bSeated = bBlocked = false;
}

void APowerLab::Carry()
{
    const FVector Eye = Player->Camera->GetComponentLocation();
    const auto Facing = Player->GetControlRotation();
    const FVector Flat = FRotator(0, Facing.Yaw, 0).Vector();
    const float Down = FMath::Clamp(static_cast<float>(-FRotator::NormalizeAxis(Facing.Pitch)), 0.f, 85.f);
    FVector Target = Eye + Flat * FMath::Lerp(155., 105., Down / 85.) + FVector(0, 0, -54. - Down * 1.3);
    Target.Z = FMath::Max(Target.Z, 46.);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ShiftCarry), false, Player);
    Query.AddIgnoredComponent(Cube);
    FHitResult Hit;
    const FVector From(Eye.X, Eye.Y, Target.Z);
    const bool bWall = GetWorld()->SweepSingleByChannel(Hit, From, Target, FQuat::Identity, ECC_Visibility,
                                                        FCollisionShape::MakeBox(FVector(42, 42, 40)), Query);
    if (bWall)
        Target = Hit.Location - Flat * 2.f;
    Handle->SetTargetLocationAndRotation(Target, FRotator::ZeroRotator);
    const FVector PadCenter(3200, 0, 41);
    const FVector Now = Cube->GetComponentLocation();
    bSeated = FVector::Dist2D(Now, PadCenter) < 64. && FVector::Dist2D(Eye, PadCenter) > 98.;
    PlaceAt = bSeated ? PadCenter : Now;
    bBlocked = FVector::Dist2D(Eye, PlaceAt) < 99. || (bWall && Hit.bStartPenetrating) ||
               GetWorld()->OverlapBlockingTestByChannel(PlaceAt, FQuat::Identity, ECC_Visibility,
                                                        FCollisionShape::MakeBox(FVector(39)), Query);
}

int32 APowerLab::CheckInteraction(bool bUse, int32 &Inputs)
{
    using namespace Shift;
    if (Flags & Finished)
        return 0;
    if (Flags & Carrying)
    {
        Carry();
        if (bUse && !bBlocked)
            Inputs |= LetGo;
        return bBlocked ? 4 : (bSeated ? 5 : 3);
    }
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ShiftFocus), false, Player);
    FHitResult Hit;
    const FVector Start = Player->Camera->GetComponentLocation();
    const FVector End = Start + Player->GetControlRotation().Vector() * Reach;
    if (GetWorld()->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Query))
    {
        for (int I = 0; I < 2; ++I)
        {
            if (Hit.GetComponent() == Buttons[I] && (Flags & (I ? Third : Second)) &&
                !(Flags & (I ? Latch3 : Latch2)))
            {
                if (bUse)
                    Inputs |= I ? Button3 : Button2;
                return 1;
            }
        }
        if (Hit.GetComponent() == Cube && (Flags & Powered3))
        {
            if (bUse)
                Inputs |= Grab;
            return 2;
        }
    }
    const FVector P = Player->GetActorLocation();
    if ((Flags & Second) && !(Flags & Latch2) && P.X > 2290 && FMath::Abs(P.Y) < 200)
        return 6;
    if ((Flags & Third) && !(Flags & Plate) && P.X > 3990 && FMath::Abs(P.Y) < 200)
        return 7;
    return 0;
}

void APowerLab::ApplyGrab(int32 Inputs, int32 Old)
{
    using namespace Shift;
    if (Inputs & (Lost | RestartSignal))
    {
        RespawnCrate();
        return;
    }
    if ((Old ^ Flags) & Carrying)
    {
        if (Flags & Carrying)
        {
            Cube->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
            Handle->GrabComponentAtLocationWithRotation(Cube, NAME_None, Cube->GetComponentLocation(),
                                                        FRotator::ZeroRotator);
            Sound("Grab");
            Carry();
        }
        else
        {
            Handle->ReleaseComponent();
            Cube->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
            Cube->SetPhysicsLinearVelocity(FVector::ZeroVector);
            Cube->SetPhysicsAngularVelocityInDegrees(FVector::ZeroVector);
            if (bSeated)
                Cube->SetWorldLocationAndRotation(PlaceAt, FRotator::ZeroRotator, false, nullptr,
                                                  ETeleportType::TeleportPhysics);
            Cube->WakeAllRigidBodies();
            bSeated = bBlocked = false;
            Sound("Land");
        }
    }
}

void APowerLab::UpdateGate(int32 I, bool bOpen, float Dt, bool bReset)
{
    auto &Gate = Gates[I];
    auto Obstructed = [&](FVector Pos) {
        const FVector D = (Pos - Gate.Base).GetAbs();
        return I == 3 ? (D.Y < 85. && D.X < 148.) : (D.X < 85. && D.Y < 167.);
    };
    const bool bOccupied = Obstructed(Player->GetActorLocation()) || Obstructed(Cube->GetComponentLocation());
    if (!bReset && !bOccupied && !Gate.bRising && !bOpen && Gate.Travel == 0.f)
        return;
    if (!bReset && bOpen && Gate.Travel == 1.f)
        return;
    const float Was = Gate.Travel;
    Gate.Travel = CastChecked<AActiveGate>(Gate.Motor)->Drive(Dt, bOpen, bOccupied, bReset);
    if (!bReset && Was != Gate.Travel && Gate.bRising != (Gate.Travel > Was))
        Sound(Gate.Travel > Was ? "GateUp" : "GateDown", (Gate.Travel > Was && I == 2) ? 1.25f : 1.f);
    Gate.bRising = !bReset && (Gate.Travel > Was || Gate.Travel >= 1.f);
}

void APowerLab::UpdateVisuals(int32 Old, float Dt, bool bReset)
{
    using namespace Shift;
    const int32 Delta = Old ^ Flags;
    const int32 GateFlags[4] = {AutoDoor, Powered2, Plate, Powered3};
    for (int I = 0; I < 4; ++I)
        UpdateGate(I, (Flags & GateFlags[I]) != 0, Dt, bReset);
    if (!bReset)
    {
        if (Delta & Flags & (Latch2 | Latch3))
            Sound("Switch");
        if (Delta & Plate)
            Sound((Flags & Plate) ? "PlateOn" : "PlateOff");
        if (Delta & Weighted & Flags)
            Sound("Switch", 1.38f);
        if (Delta & Finished & Flags)
            Sound("Complete");
    }
    if (bReset || !bStarted || Delta || bLastAligned != bSeated)
    {
        bLastAligned = bSeated;
        UMaterialInterface *On = Finish({.016f, .92f, .66f, 1}, 2.3f);
        UMaterialInterface *Off = Finish({.21f, .31f, .36f, 1}, .22f);
        UMaterialInterface *Amber = Finish({1, .19f, .012f, 1}, .67f);
        for (int I = 0; I < 4; ++I)
        {
            for (auto *PartMesh : Indicators[I])
                PartMesh->SetMaterial(0, (Flags & GateFlags[I]) ? On : Off);
        }
        for (int I = 0; I < 2; ++I)
        {
            const bool bOn = (Flags & (I ? Latch3 : Latch2)) != 0;
            Caps[I]->SetRelativeLocation({bOn ? -8. : -10., 0, 0});
            Indicators[I ? 3 : 1].Last()->SetMaterial(0, bOn ? On : Amber);
        }
        for (auto *Piece : Corners)
            Piece->SetMaterial(0, ((Flags & Weighted) || bSeated) ? On : Amber);
        Pad->SetRelativeLocation({3200, 0, (Flags & Plate) ? .85 : 3.8});
    }
    // A short pair of pulses points at the side cabinet after a second unsuccessful attempt.
    if (CabinetHint > 0.f)
    {
        CabinetHint = (Flags & Latch3) ? 0.f : FMath::Max(0.f, CabinetHint - Dt);
        if (!(Flags & Latch3))
        {
            const bool Flash = CabinetHint > .82f || (CabinetHint > .21f && CabinetHint < .54f);
            Indicators[3].Last()->SetMaterial(0, Finish({1, .19f, .012f, 1}, Flash ? 4.f : .67f));
            Cube->SetMaterial(0, Finish({1, .22f, .018f, 1}, Flash ? 1.4f : 0.f));
        }
        else
            Cube->SetMaterial(0, Finish({1, .22f, .018f, 1}));
    }
    const bool bHint = HintTime > 1.f && HintTime < 2.1f;
    for (int I = 0; I < 3; ++I)
    {
        const bool bOn = (Flags & (I == 0 ? Latch2 : (I == 1 ? Latch3 : Plate))) != 0;
        const float Fraction = !bOn ? 0.f : I == 2 ? 1.f : FMath::Min(1.f, Pulse[I] + Dt * 4.f);
        const bool bChanged = I < 2 && Fraction != Pulse[I];
        if (I < 2)
            Pulse[I] = Fraction;
        if (!Delta && !bChanged && bStarted && !bReset && !(I == 0 && (bHint || bHintWasLit)))
            continue;
        const auto Idle = Finish({.28f, .42f, .48f, 1}, .32f);
        const auto Live = Finish({.015f, 1, .70f, 1}, 2.1f);
        const auto Warm = Finish({1, .23f, .015f, 1}, 1.1f);
        for (int K = 0; K < Cables[I].Num(); ++K)
        {
            const bool bFlash = I == 0 && bHint && FMath::Abs(K - (2.f - HintTime) * Cables[I].Num()) <= 2.f;
            Cables[I][K]->SetMaterial(0, K < Fraction * Cables[I].Num() ? Live : (bFlash ? Warm : Idle));
        }
    }
    bHintWasLit = bHint;
    if (Delta)
        OnCircuitChanged(Old, Flags);
    bStarted = true;
}

void APowerLab::Tick(float Dt)
{
    Super::Tick(Dt);
    if (!IsValid(Player))
        Player = Cast<AShiftPlayer>(UGameplayStatics::GetPlayerPawn(this, 0));
    if (!Player || !Player->GetController() || !Logic || !Logic->HasActorBegunPlay())
        return;
    Age += Dt;
    if (bReplay)
        Walkthrough(Dt);
    using namespace Shift;
    const auto P = Player->GetActorLocation();
    const auto C = Cube->GetComponentLocation();
    const auto OnPad = [](FVector V) { return FMath::Abs(V.X - 3200) <= 100 && FMath::Abs(V.Y) <= 150; };
    int32 Inputs = FMath::Clamp(FMath::RoundToInt(Dt * 1000.f), 1, 200) << 16;
    if (P.X >= 900 && P.X <= 1200 && FMath::Abs(P.Y) <= 200)
        Inputs |= Sense;
    if (P.X >= 1620)
        Inputs |= Enter2;
    if (P.X >= 2920)
        Inputs |= Enter3;
    if (P.X >= 4320)
        Inputs |= Exit;
    if (OnPad(P) && Player->GetCharacterMovement()->IsMovingOnGround() && P.Z < 105.)
        Inputs |= Foot;
    if (OnPad(C) && C.Z > 37. && C.Z < 42.5 && Cube->GetPhysicsLinearVelocity().Size() < 10.)
        Inputs |= Resting;
    if (C.Z < -200 || C.X > 4600 || C.X < 0 || FMath::Abs(C.Y) > 625 || C.Z > 510)
        Inputs |= Lost;
    const bool bUse = Player->ConsumeInteract();
    const int32 Prompt = CheckInteraction(bUse, Inputs);
    HintTime = Prompt == 6 ? HintTime + Dt : 0.f;
    ResetTime = Player->IsResetDown() ? ResetTime + Dt : 0.f;
    if (ResetTime >= 1.f || bRequestReset)
    {
        Inputs = RestartSignal;
        ResetTime = 0.f;
        bRequestReset = false;
    }
    const int32 Old = Flags;
    const int32 Next = CastChecked<AActiveRules>(Logic)->Advance(Inputs);
    if (Next < 0)
    {
        if (!bBindingError)
            UE_LOG(LogTemp, Error, TEXT("SHIFT Advance failed with %d"), Next);
        bBindingError = true;
    }
    else
    {
        bBindingError = false;
        Flags = Next;
    }
    const int32 Room = (Flags & Third) ? 3 : ((Flags & Second) ? 2 : 1);
    if (Inputs & RestartSignal)
    {
        Player->ResetView({Room == 1 ? 120. : (Room == 2 ? 1620. : 2920.), 0, 2});
        ExitCount = 0;
        HintTime = 0;
        CabinetHint = 0;
        Cube->SetMaterial(0, Finish({1, .22f, .018f, 1}));
        bHasMoved = false;
    }
    if (!(Inputs & RestartSignal) && (Old & Plate) && !(Flags & (Plate | Latch3)) && ++ExitCount == 2)
        CabinetHint = 1.1f;
    if (P.X > 150 || FMath::Abs(P.Y) > 30)
        bHasMoved = true;
    ApplyGrab(Inputs, Old);
    UpdateVisuals(Old, Dt, (Inputs & RestartSignal) != 0);
    if (Old != Flags || (Inputs & (Grab | Button2 | Button3 | LetGo | RestartSignal | Lost)))
        UE_LOG(LogTemp, Display, TEXT("SHIFT step=%d sample=%x flags=%d -> %d room=%d pos=%s cube=%s"), Step,
               Inputs & 65535, Old, Flags, Room, *P.ToCompactString(), *C.ToCompactString());
    if (auto *PC = Cast<APlayerController>(Player->GetController()))
    {
        if ((Old ^ Flags) & Finished)
        {
            PC->SetIgnoreMoveInput((Flags & Finished) != 0);
            PC->SetIgnoreLookInput((Flags & Finished) != 0);
        }
        if (auto *HUD = Cast<AShiftHUD>(PC->GetHUD()))
        {
            HUD->Room = Room;
            HUD->Prompt = Prompt;
            HUD->bShowMove = Room == 1 && !bHasMoved;
            HUD->ResetProgress = ResetTime;
            HUD->bComplete = (Flags & Finished) != 0;
            HUD->bBindingError = bBindingError;
            HUD->bCharged = (Flags & (AutoDoor | Powered2 | Plate)) != 0;
        }
    }
}
