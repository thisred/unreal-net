#include "OrbitPanel.h"

#include "Blueprint/WidgetTree.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Styling/CoreStyle.h"

namespace
{
FLinearColor OrbitInk(uint32 Hex)
{
    return FLinearColor::FromSRGBColor(FColor((Hex >> 16) & 255, (Hex >> 8) & 255, Hex & 255));
}
} // namespace

void UOrbitPanel::BuildView()
{
    UBorder* Backdrop = WidgetTree->ConstructWidget<UBorder>();
    WidgetTree->RootWidget = Backdrop;
    Backdrop->SetBrushColor(OrbitInk(0x08121E));
    Backdrop->SetPadding(FMargin(0));
    UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>();
    Backdrop->SetContent(Canvas);

    auto Place = [Canvas](UWidget* View, float X, float Y, float Width, float Height) {
        UCanvasPanelSlot* Cell = Canvas->AddChildToCanvas(View);
        Cell->SetAnchors(FAnchors(.5f));
        Cell->SetPosition(FVector2D(X - 640.f, Y - 360.f));
        Cell->SetSize(FVector2D(Width, Height));
    };

    auto MakeText = [this](FName Id, int32 Size, int32 Tracking, uint32 Ink, ETextJustify::Type Align) {
        UTextBlock* Text = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), Id);
        FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), Size);
        Font.LetterSpacing = Tracking;
        Text->SetFont(Font);
        Text->SetJustification(Align);
        Text->SetColorAndOpacity(FSlateColor(OrbitInk(Ink)));
        Text->SetVisibility(ESlateVisibility::HitTestInvisible);
        return Text;
    };

    auto Label = [&](FName Id, const TCHAR* Initial, int32 X, int32 Y, int32 Width, int32 Size, int32 Tracking,
                     uint32 Ink, ETextJustify::Type Align = ETextJustify::Left) {
        UTextBlock* Text = MakeText(Id, Size, Tracking, Ink, Align);
        Place(Text, X, Y, Width, Size * 2 + 8);
        Text->SetText(FText::FromString(Initial));
        return Text;
    };

    constexpr uint32 White = 0xEAF5FF;
    constexpr uint32 Silver = 0x9BB3CB;
    constexpr uint32 Dim = 0x6B8BA7;
    constexpr uint32 Cyan = 0x63EDDA;
    Label(NAME_None, TEXT("ORBIT"), 122, 31, 170, 21, 210, White);
    Label(NAME_None, TEXT("DEEP SPACE    /    OBSERVATORY"), 291, 40, 465, 10, 155, Silver);
    ModuleLabel = Label(TEXT("ModuleLabel"), TEXT(""), 938, 39, 226, 11, 135, White, ETextJustify::Right);

    Label(NAME_None, TEXT("000"), 310, 109, 60, 9, 80, Dim, ETextJustify::Center);
    Label(NAME_None, TEXT("090"), 547, 349, 60, 9, 80, Dim, ETextJustify::Center);
    Label(NAME_None, TEXT("180"), 310, 588, 60, 9, 80, Dim, ETextJustify::Center);
    Label(NAME_None, TEXT("270"), 73, 349, 60, 9, 80, Dim, ETextJustify::Center);

    Sector = Label(TEXT("Sector"), TEXT(""), 729, 133, 455, 12, 115, Cyan);
    Headline = Label(TEXT("Headline"), TEXT(""), 699, 166, 510, 34, -18, White);
    Label(NAME_None, TEXT("SIGNAL"), 703, 274, 260, 11, 160, Silver);
    Label(NAME_None, TEXT("SCANS"), 1029, 274, 155, 11, 160, Silver);
    PercentLabel = Label(TEXT("PercentLabel"), TEXT(""), 697, 297, 285, 51, -20, White);
    CountLabel = Label(TEXT("CountLabel"), TEXT(""), 1025, 297, 173, 51, -20, White);

    Signal = WidgetTree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass(), TEXT("Signal"));
    Place(Signal, 703, 399, 481, 12);
    FProgressBarStyle Meter;
    Meter.SetBackgroundImage(FSlateRoundedBoxBrush(OrbitInk(0x233951), 6.f))
        .SetFillImage(FSlateRoundedBoxBrush(FLinearColor::White, 6.f))
        .SetEnableFillAnimation(false);
    Signal->SetWidgetStyle(Meter);
    Signal->SetFillColorAndOpacity(OrbitInk(Cyan));

    Status = Label(TEXT("Status"), TEXT(""), 729, 439, 474, 13, 15, Silver);
    enum class EOrbitButton
    {
        Primary,
        Secondary,
        Compact
    };
    auto MakeButton = [&](FName Id, FName LabelId, TObjectPtr<UTextBlock>& Caption, float X, float Width,
                          EOrbitButton Variant) {
        const bool bCompact = Variant == EOrbitButton::Compact;
        const bool bPrimary = Variant == EOrbitButton::Primary;
        UButton* Button = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), Id);
        Place(Button, X, bCompact ? 578 : 500, Width, bCompact ? 36 : 66);
        Button->SetCursor(EMouseCursor::Hand);
        const float Radius = bCompact ? 7.f : 10.f;
        const FLinearColor Base = bPrimary ? FLinearColor::White : OrbitInk(bCompact ? 0x0D1C2C : 0x112235);
        const FLinearColor Edge = bPrimary ? FLinearColor::White : OrbitInk(bCompact ? 0x2A455F : 0x385670);
        const FLinearColor Hover = bPrimary ? FLinearColor::White * 1.24f : OrbitInk(0x1C3850);
        FButtonStyle ButtonStyle;
        ButtonStyle.SetNormal(FSlateRoundedBoxBrush(Base, Radius, Edge, 1.f))
            .SetHovered(FSlateRoundedBoxBrush(Hover, Radius, Edge * 1.4f, 1.f))
            .SetPressed(FSlateRoundedBoxBrush(Base * .74f, Radius, Edge, 1.f))
            .SetNormalPadding(FMargin(0))
            .SetPressedPadding(FMargin(0, 2, 0, 0));
        Button->SetStyle(ButtonStyle);
        Caption = MakeText(LabelId, bCompact ? 12 : 15, bCompact ? 50 : 20, bPrimary ? 0x071622 : White,
                           ETextJustify::Center);
        Button->SetContent(Caption);
        return Button;
    };
    Scan = MakeButton(TEXT("Scan"), TEXT("ScanLabel"), ScanLabel, 703, 324, EOrbitButton::Primary);
    Reset = MakeButton(TEXT("Reset"), TEXT("ResetLabel"), ResetLabel, 1043, 141, EOrbitButton::Secondary);
    Swap = MakeButton(TEXT("Swap"), TEXT("SwapLabel"), SwapLabel, 703, 481, EOrbitButton::Compact);

    Label(NAME_None, TEXT("TELEMETRY"), 74, 657, 175, 10, 125, Silver);
    Label(NAME_None, TEXT("UNREAL ENGINE  5.7     /     .NET  11"), 717, 657, 490, 10, 125, Silver,
          ETextJustify::Right);
}
