#include "OrbitPanel.h"

#include "Components/Button.h"
#include "Components/ProgressBar.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextBlock.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Input/HittestGrid.h"
#include "Layout/WidgetPath.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "OrbitBridge.h"
#include "UObject/UObjectArray.h"
#include "UnrealClient.h"
#include "Widgets/SWindow.h"

namespace
{
bool ClickThroughSlate(UButton* Button)
{
    FSlateApplication& App = FSlateApplication::Get();
    const TSharedPtr<SWidget> Target = Button->GetCachedWidget();
    const TSharedPtr<SWindow> Window = Target ? App.FindWidgetWindow(Target.ToSharedRef()) : nullptr;
    if (!Window || !Button->GetIsEnabled())
    {
        return false;
    }

    // Route through the hidden window's own hit-test grid without moving the desktop cursor.
    const FVector2f Position = Button->GetCachedGeometry().GetAbsolutePositionAtCoordinates(FVector2f(.5f, .5f));
    auto Path = Window->GetHittestGrid().GetBubblePath(Position, 0.f, false, 0);
    const FWidgetPath Hit(MoveTemp(Path));
    if (!Hit.IsValid() || !Hit.ContainsWidget(Target.Get()))
    {
        return false;
    }

    const TSet<FKey> Empty;
    const TSet<FKey> Pressed{EKeys::LeftMouseButton};
    const FPointerEvent Move(0u, Position, Position, Empty, EKeys::Invalid, 0.f, FModifierKeysState());
    const FPointerEvent Down(0u, Position, Position, Pressed, EKeys::LeftMouseButton, 0.f, FModifierKeysState());
    const FPointerEvent Up(0u, Position, Position, Empty, EKeys::LeftMouseButton, 0.f, FModifierKeysState());
    App.RoutePointerMoveEvent(Hit, Move, false);
    const bool bDown = App.RoutePointerDownEvent(Hit, Down).IsEventHandled();
    const bool bUp = App.RoutePointerUpEvent(Hit, Up).IsEventHandled();
    return bDown && bUp;
}

FString QuoteText(const UTextBlock* Label)
{
    FString Value = Label->GetText().ToString();
    Value.ReplaceInline(TEXT("\""), TEXT("\"\""));
    Value.ReplaceInline(TEXT("\r"), TEXT(" "));
    Value.ReplaceInline(TEXT("\n"), TEXT(" "));
    return FString::Printf(TEXT("\"%s\""), *Value);
}

TArray<AActor*> FindManagedTargets(UWorld* World)
{
    TArray<AActor*> Targets;
    if (World)
    {
        const FName ManagedTag(TEXT("Orbit.Managed"));
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            if (It->ActorHasTag(ManagedTag) && !It->IsActorBeingDestroyed())
            {
                Targets.Add(*It);
            }
        }
    }
    return Targets;
}

FString ReadActorFields(UWorld* World)
{
    const auto Targets = FindManagedTargets(World);
    AActor* Target = Targets.Num() == 1 ? Targets[0] : nullptr;
    const uint32 Id = Target ? Target->GetUniqueID() : 0;
    // UE can reuse an object's index after GC. The weak object serial distinguishes its next occupant.
    const int32 Serial = Target ? GUObjectArray.GetSerialNumber(static_cast<int32>(Id)) : 0;
    const FVector Position = Target ? Target->GetActorLocation() : FVector::ZeroVector;
    FString Fields = FString::Printf(TEXT(",%d,%u,%d,%.9f,%.9f,%.9f"), Targets.Num(), Id, Serial, Position.X,
                                     Position.Y, Position.Z);
    const UStaticMeshComponent* Mesh = Target ? Target->FindComponentByClass<UStaticMeshComponent>() : nullptr;
    const uint32 MeshId = Mesh ? Mesh->GetUniqueID() : 0;
    const int32 MeshSerial = Mesh ? GUObjectArray.GetSerialNumber(static_cast<int32>(MeshId)) : 0;
    const FVector Center = Mesh ? Mesh->GetComponentLocation() : FVector::ZeroVector;
    const FVector Scale = Mesh ? Mesh->GetComponentScale() : FVector::ZeroVector;
    Fields +=
        FString::Printf(TEXT(",%s,%s,%s,%u,%d,%d,%.9f,%.9f,%.9f,%.9f,%.9f,%.9f"),
                        *GetPathNameSafe(Target ? Target->GetClass() : nullptr), *GetNameSafe(Mesh),
                        *GetNameSafe(Mesh ? Mesh->GetStaticMesh() : nullptr), MeshId, MeshSerial,
                        Mesh && Mesh->IsVisible() ? 1 : 0, Center.X, Center.Y, Center.Z, Scale.X, Scale.Y, Scale.Z);
    return Fields;
}
} // namespace

void UOrbitPanel::RunProbe()
{
    const int32 Index = ProbeStep / 2;
    const FString Stem = ProbeDir / FString::Printf(TEXT("%02d"), Index);
    WaitFrames = 1;
    if (ProbeStep % 2 == 0)
    {
        if (!FPaths::FileExists(Stem + TEXT(".go")))
        {
            return;
        }
        if (Index == 28)
        {
            const bool bMounted = MountId && FindManagedTargets(GetWorld()).Num() == 1;
            FOrbitBridge::Unmount(MountId);
            MountId = 0;
            if (bMounted && FindManagedTargets(GetWorld()).IsEmpty())
            {
                FFileHelper::SaveStringToFile(TEXT("empty"), *(ProbeDir / TEXT("unmounted.txt")),
                                              FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
            }
            ProbeDir.Reset();
            FPlatformMisc::RequestExit(false);
            return;
        }

        if (Index == 23)
        {
            const auto Targets = FindManagedTargets(GetWorld());
            if (Targets.Num() != 1 || !Targets[0]->Destroy())
                LastResult = -102;
        }
        UButton* Target = Scan.Get();
        if (Index == 10 || Index == 23 || Index == 25)
        {
            Target = Reset.Get();
        }
        else if ((Index >= 12 && Index <= 20 && Index % 2 == 0) || Index == 24 || Index == 27)
        {
            Target = Swap.Get();
        }
        if (Index != 0 && LastResult == 0 && !ClickThroughSlate(Target))
        {
            LastResult = -101;
        }
        ++ProbeStep;
        WaitFrames = 12;
        return;
    }

    FString Record = FString::Printf(
        TEXT("%u,%u,%u,%u,%u,%u,%u,%u,%d,%.6f,%d,%s,%s,%s,%s,%s,%s,%s,%s,%s"), FPlatformProcess::GetCurrentProcessId(),
        GetUniqueID(), Scan->GetUniqueID(), Reset->GetUniqueID(), Swap->GetUniqueID(), Signal->GetUniqueID(),
        PercentLabel->GetUniqueID(), CountLabel->GetUniqueID(), LastResult, static_cast<double>(Signal->GetPercent()),
        Scan->GetIsEnabled() ? 1 : 0, *QuoteText(PercentLabel.Get()), *QuoteText(CountLabel.Get()),
        *QuoteText(Headline.Get()), *QuoteText(Status.Get()), *QuoteText(Sector.Get()), *QuoteText(ScanLabel.Get()),
        *QuoteText(ResetLabel.Get()), *QuoteText(ModuleLabel.Get()), *QuoteText(SwapLabel.Get()));
    Record += ReadActorFields(GetWorld());
    FScreenshotRequest::RequestScreenshot(Stem + TEXT(".png"), true, false);
    FFileHelper::SaveStringToFile(Record, *(Stem + TEXT(".csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    ++ProbeStep;
    WaitFrames = 3;
}
