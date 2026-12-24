#include "PowerLab.h"
#include "LabSignals.h"
#include "ShiftPlayer.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "InputCoreTypes.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "UnrealClient.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/PlatformFileManager.h"

void APowerLab::Snapshot(const FString &Id)
{
    if (FParse::Param(FCommandLine::Get(), TEXT("NoShiftShots")))
        return;
    const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ShiftTest"));
    IFileManager::Get().MakeDirectory(*Directory, true);
    FScreenshotRequest::RequestScreenshot(Directory / (Id + TEXT(".png")), false, false);
}

// Opt-in integration run. Traverse the lab with character movement, trace from the
// real camera, then let Chaos transport the box. No direct writes to puzzle state.
void APowerLab::Walkthrough(float Dt)
{
    using namespace Shift;
    StepTime += Dt;
    const auto P = Player->GetActorLocation();
    const auto Eye = Player->Camera->GetComponentLocation();
    const auto Input = [&](FKey Key, bool Down) {
        auto *PC = CastChecked<APlayerController>(Player->GetController());
        const FInputDeviceId Device = IPlatformInputDeviceMapper::Get().GetDefaultInputDevice();
        PC->InputKey(FInputKeyEventArgs(GetWorld()->GetGameViewport()->Viewport, Device, Key,
                                        Down ? IE_Pressed : IE_Released, Down ? 1.f : 0.f, false,
                                        FPlatformTime::Cycles64()));
    };
    const auto Use = [&]() {
        Input(EKeys::E, true);
        bUsePressed = true;
    };
    if (bUsePressed && StepTime > .075f)
    {
        Input(EKeys::E, false);
        bUsePressed = false;
    }
    auto Aim = [&](FVector Target) { Player->GetController()->SetControlRotation((Target - Eye).Rotation()); };
    auto Next = [&]() {
        UE_LOG(LogTemp, Display, TEXT("SHIFT CHECK %02d t=%.2f flags=%d player=%s cube=%s"), Step, Age, Flags,
               *P.ToCompactString(), *Cube->GetComponentLocation().ToCompactString());
        ++Step;
        StepTime = 0;
    };
    auto Travel = [&](double X, double Y, FVector Target) {
        Aim(Target);
        const FVector D(X - P.X, Y - P.Y, 0);
        if (D.Size() < 10)
        {
            Player->GetCharacterMovement()->StopMovementImmediately();
            Next();
            return;
        }
        Player->AddMovementInput(D.GetSafeNormal(), FMath::Clamp(D.Size() / 90., .22, 1.));
    };
    auto Photo = [&](const TCHAR *Id, float Wait = .55f) {
        if (StepTime > Wait)
        {
            Snapshot(Id);
            Next();
        }
    };
    auto End = [&](bool Pass) {
        const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ShiftTest"));
        IFileManager::Get().MakeDirectory(*Dir, true);
        const FString Report =
            FString::Printf(TEXT("%s step=%d seconds=%.2f state=%d player=%s crate=%s sounds=%d rules=%s"),
                            Pass ? TEXT("PASS") : TEXT("FAIL"), Step, Age, Flags, *P.ToCompactString(),
                            *Cube->GetComponentLocation().ToCompactString(), Samples.Num(), *GetNameSafe(Logic));
        UE_LOG(LogTemp, Display, TEXT("SHIFT TEST %s"), *Report);
        FFileHelper::SaveStringToFile(Report, *(Dir / TEXT("Result.txt")));
        bReplay = false;
        FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 2);
    };
    if (StepTime > (bWaitingPatch ? 120.f : 7.f) || (Age > 2 && bBindingError))
    {
        Snapshot(TEXT("Failure"));
        End(false);
        return;
    }
    switch (Step)
    {
        case 0:
            Photo(TEXT("01-Arrival"), 1.35f);
            break;
        case 1:
            if (!bBeginWalk && P.X <= 183)
            {
                Input(EKeys::W, true);
                bBeginWalk = true;
            }
            if (P.X > 183)
            {
                if (bBeginWalk)
                {
                    Input(EKeys::W, false);
                    bBeginWalk = false;
                }
                Travel(370, 302, {545, 300, 155});
            }
            break;
        case 2:
            Travel(748, 307, {900, 295, 160});
            break;
        case 3:
            Travel(836, 28, {1200, 0, 157});
            break;
        case 4:
            Photo(TEXT("01-Automatic"));
            break;
        case 5:
            Travel(1105, 0, {1510, 0, 153});
            break;
        case 6:
            if ((Flags & AutoDoor) && Gates[0].Travel > .99f)
                Next();
            break;
        case 7:
            Travel(1660, 0, {2480, -102, 119});
            break;
        case 8:
            if (Flags & Second)
                Photo(TEXT("02-Circuit"));
            break;
        case 9:
            Travel(1920, -234, {2100, -250, 115});
            break;
        case 10:
            Aim({2100, -250, 115});
            Photo(TEXT("02-Switch"));
            break;
        case 11:
            Use();
            Next();
            break;
        case 12:
            if (Flags & Latch2)
            {
                bRequestReset = true;
                Next();
            }
            break;
        case 13:
            if (Flags == Second && StepTime > .45f)
                Next();
            break;
        case 14:
            Travel(1920, -234, {2100, -250, 115});
            break;
        case 15:
            if (StepTime > .2f)
            {
                Use();
                Next();
            }
            break;
        case 16:
            if ((Flags & Powered2) && Gates[1].Travel >= 1.f)
                Next();
            break;
        case 17:
            Travel(1950, 0, {2500, -80, 118});
            break;
        case 18:
            Photo(TEXT("02-Activated"));
            break;
        case 19:
            Travel(2960, 0, {4120, 34, 97});
            break;
        case 20:
            if (Flags & Third)
                Photo(TEXT("03-Arrival"));
            break;
        case 21:
            Travel(3200, 0, {4200, 92, 59});
            break;
        case 22:
            if ((Flags & Plate) && Gates[2].Travel >= 1.f)
                Photo(TEXT("03-Standing"));
            break;
        case 23:
            Travel(3480, 0, {4200, 30, 144});
            break;
        case 24:
            if (!(Flags & Plate) && Gates[2].Travel == 0.f)
                Next();
            break;
        case 25:
            Travel(3600, 110, {3600, 285, 115});
            break;
        case 26:
            Aim({3600, 285, 115});
            Photo(TEXT("03-Locker"));
            break;
        case 27:
            Use();
            Next();
            break;
        case 28:
            if ((Flags & Powered3) && Gates[3].Travel >= 1.f)
                Next();
            break;
        case 29:
            Travel(3750, 212, {3750, 450, 42});
            break;
        case 30:
            Aim(Cube->GetComponentLocation());
            Photo(TEXT("03-Weight"));
            break;
        case 31:
            Use();
            Next();
            break;
        case 32:
            if ((Flags & Carrying) && StepTime > .5f)
                Next();
            break;
        case 33:
            Travel(3750, 0, {3750, 405, 140});
            break;
        case 34:
            Aim({3200, 0, 134});
            if (StepTime > .7f)
                Next();
            break;
        case 35:
            Travel(3350, 0, {3200, 0, 105});
            break;
        case 36:
            Aim({3200, 0, 117});
            if (bSeated && !bBlocked && !(Flags & Plate))
                Photo(TEXT("03-Carry"), .95f);
            break;
        case 37:
            Use();
            Next();
            break;
        case 38:
            if ((Flags & Weighted) && (Flags & Plate))
            {
                Aim({3200, 0, 45});
                if (FParse::Param(FCommandLine::Get(), TEXT("ShiftReloadTest")) && StepTime > .85f)
                {
                    const FString Dir = FPaths::ProjectSavedDir() / TEXT("ShiftTest");
                    const FString Token = FString::FromInt(FPlatformProcess::GetCurrentProcessId());
                    if (!bWaitingPatch)
                    {
                        IFileManager::Get().MakeDirectory(*Dir, true);
                        FFileHelper::SaveStringToFile(Token, *(Dir / TEXT("Seated.txt")));
                        bWaitingPatch = true;
                    }
                    FString Received;
                    if (!FFileHelper::LoadFileToString(Received, *(Dir / TEXT("Resume.txt"))) ||
                        Received.TrimStartAndEnd() != Token)
                        break;
                    bWaitingPatch = false;
                }
                Photo(TEXT("03-Seated"), 1.1f);
            }
            break;
        case 39:
            Travel(3720, 0, {4200, 0, 150});
            break;
        case 40:
            if ((Flags & Weighted) && Gates[2].Travel == 1.f)
                Photo(TEXT("03-Powered"));
            break;
        case 41:
            // Crossing the finish line locks movement, so success is the crossing, not a point beyond it.
            if (Flags & Finished)
                Next();
            else
                Travel(4370, 0, {4600, 0, 165});
            break;
        case 42:
            if (Flags & Finished)
                Photo(TEXT("04-Complete"), .95f);
            break;
        case 43:
            if (StepTime > .6f)
            {
                Input(EKeys::R, true);
                Next();
            }
            break;
        default:
            if (StepTime > 1.4f)
            {
                Input(EKeys::R, false);
                End(Flags == 0 && P.X < 150 && Samples.Num() == 8 && !bBindingError);
            }
            break;
    }
}
