#include "OrbitPanel.h"

#include "Components/Button.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Input/HittestGrid.h"
#include "Layout/WidgetPath.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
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
        if (Index == 24)
        {
            ProbeDir.Reset();
            FPlatformMisc::RequestExit(false);
            return;
        }

        UButton* Target = Scan.Get();
        if (Index == 10 || Index == 23)
        {
            Target = Reset.Get();
        }
        else if (Index >= 12 && Index <= 20 && Index % 2 == 0)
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

    const FString Record = FString::Printf(
        TEXT("%u,%u,%u,%u,%u,%u,%u,%u,%d,%.6f,%d,%s,%s,%s,%s,%s,%s,%s,%s,%s"), FPlatformProcess::GetCurrentProcessId(),
        GetUniqueID(), Scan->GetUniqueID(), Reset->GetUniqueID(), Swap->GetUniqueID(), Signal->GetUniqueID(),
        PercentLabel->GetUniqueID(), CountLabel->GetUniqueID(), LastResult, static_cast<double>(Signal->GetPercent()),
        Scan->GetIsEnabled() ? 1 : 0, *QuoteText(PercentLabel.Get()), *QuoteText(CountLabel.Get()),
        *QuoteText(Headline.Get()), *QuoteText(Status.Get()), *QuoteText(Sector.Get()), *QuoteText(ScanLabel.Get()),
        *QuoteText(ResetLabel.Get()), *QuoteText(ModuleLabel.Get()), *QuoteText(SwapLabel.Get()));
    FScreenshotRequest::RequestScreenshot(Stem + TEXT(".png"), true, false);
    FFileHelper::SaveStringToFile(Record, *(Stem + TEXT(".csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    ++ProbeStep;
    WaitFrames = 3;
}
