#include "ShiftHUD.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Fonts/SlateFontInfo.h"

void AShiftHUD::DrawHUD()
{
    Super::DrawHUD();
    if (!Canvas || !Canvas->Canvas || Canvas->SizeY <= 0 || Canvas->SizeX <= 0 || !GEngine)
    {
        return;
    }

    // Work in a centred 900-unit-high view. Preserve the corners in tall windows
    // and avoid stretching the interface sideways on wide monitors.
    const float Unit = FMath::Min(Canvas->SizeX / 920.f, Canvas->SizeY / 900.f);
    const float W = Canvas->SizeX / Unit;
    const float H = Canvas->SizeY / Unit;
    const float CX = W * .5f;
    const float CY = H * .5f;
    const float Margin = 32;
    const float Hold = FMath::Clamp(ResetProgress, 0.f, 1.f);

    const FLinearColor Ink(.006f, .016f, .027f, .88f);
    const FLinearColor White(.94f, .98f, 1);
    const FLinearColor Soft(.56f, .70f, .77f);
    const FLinearColor Track(.14f, .22f, .26f);
    const FLinearColor Live(.16f, 1.f, .75f);
    const FLinearColor Amber(1.f, .55f, .13f);

    const auto Fill = [&](float X, float Y, float Width, float Height, FLinearColor Tint) {
        if (Width > 0.f && Height > 0.f)
        {
            DrawRect(Tint, FMath::RoundToFloat(X * Unit), FMath::RoundToFloat(Y * Unit),
                     FMath::Max(1.f, FMath::RoundToFloat(Width * Unit)),
                     FMath::Max(1.f, FMath::RoundToFloat(Height * Unit)));
        }
    };
    const auto Print = [&](const TCHAR *String, float X, float Y, float Points, FLinearColor Tint,
                           bool bCenter = false, bool bBold = true) {
        // Canvas needs a UFont-backed style. Rasterize the engine's bundled
        // Roboto at display size instead of scaling an already rendered glyph.
        static const FName Bold(TEXT("Bold"));
        static const FName Regular(TEXT("Regular"));
        const FSlateFontInfo Font(UEngine::GetSmallFont(), FMath::Max(6.f, Points * Unit), bBold ? Bold : Regular);
        FCanvasTextStringViewItem Item(FVector2D(FMath::RoundToFloat(X * Unit), FMath::RoundToFloat(Y * Unit)),
                                       FStringView(String), Font, Tint);
        Item.bCentreX = bCenter;
        Item.bCentreY = true;
        Canvas->DrawItem(Item);
    };
    const auto Key = [&](const TCHAR *Caption, float X, float Y, float Width, FLinearColor Tint) {
        Fill(X, Y - 13, Width, 26, Tint);
        Print(Caption, X + Width * .5f, Y, 12, Ink, true);
    };
    const auto ResetHint = [&](float X, float Y) {
        Fill(X, Y, 182, 48, Ink);
        Key(TEXT("R"), X + 12, Y + 24, 27, Hold > 0 ? Live : White);
        Print(bComplete ? TEXT("Hold to replay") : TEXT("Hold to reset"), X + 50, Y + 24, 13, White);
        if (Hold > 0.f)
        {
            Fill(X, Y + 45, 182, 3, Track);
            Fill(X, Y + 45, 182 * Hold, 3, Live);
        }
    };

    if (bComplete && !bBindingError)
    {
        Fill(0, 0, W, H, FLinearColor(.004f, .017f, .028f, .72f));
        Print(TEXT("POWER  SHIFT      /      03  OF  03"), CX, CY - 110, 14, Live, true);
        Print(TEXT("Calibration complete"), CX, CY - 43, 43, White, true);
        for (int32 I = -1; I <= 1; ++I)
        {
            Fill(CX + 87 * I - 39, CY + 17, 78, 5, Live);
        }
        ResetHint(CX - 91, CY + 72);
        Print(TEXT("ESC    Exit"), CX, CY + 139, 13, Soft, true, false);
        return;
    }

    // The chamber strip mirrors the numbered plaques on the facility walls.
    static const TCHAR *const Names[] = {TEXT("Orientation"), TEXT("Circuit"), TEXT("Counterweight")};
    static const TCHAR *const Numbers[] = {TEXT("01"), TEXT("02"), TEXT("03")};
    const int32 Index = FMath::Clamp(Room, 1, 3) - 1;
    Fill(Margin, Margin, 274, 75, Ink);
    Print(Numbers[Index], Margin + 39, Margin + 35, 32, White, true);
    for (int32 I = 0; I < 3; ++I)
    {
        Fill(Margin + 14 + I * 18, Margin + 61, 14, 3, I <= Index ? Live : Track);
    }
    Fill(Margin + 77, Margin + 14, 1, 47, Track);
    Print(TEXT("POWER  SHIFT"), Margin + 95, Margin + 23, 11, Soft);
    Print(POWER_MANAGED ? TEXT("C#") : TEXT("C++"), Margin + 244, Margin + 23, 10, Soft, true);
    Print(Names[Index], Margin + 94, Margin + 49, 17, White);

    // Colour is redundant with the text and the lamp's open/closed silhouette.
    const float StatusX = W - Margin - 154;
    const FLinearColor Lamp = bCharged ? Live : Soft;
    Fill(StatusX, Margin, 154, 42, Ink);
    Fill(StatusX + 15, Margin + 13, 15, 2, Lamp);
    Fill(StatusX + 15, Margin + 15, 2, 14, Lamp);
    Fill(StatusX + 28, Margin + 15, 2, 14, Lamp);
    if (!bCharged)
    {
        Fill(StatusX + 19, Margin + 17, 7, 12, Lamp);
    }
    Print(bCharged ? TEXT("EXIT ONLINE") : TEXT("EXIT OFFLINE"), StatusX + 43, Margin + 21, 12, Lamp);
    ResetHint(W - Margin - 182, H - Margin - 48);

    if (bBindingError)
    {
        Fill(CX - 241, CY - 43, 482, 86, Ink);
        Print(TEXT("Gameplay connection unavailable"), CX, CY - 15, 18, Amber, true);
        Print(TEXT("Check the UnrealBindings log."), CX, CY + 16, 14, White, true, false);
        return;
    }

    const bool bCanUse = Prompt == 1 || Prompt == 2 || Prompt == 3 || Prompt == 5;
    Fill(CX - 3, CY - 3, 6, 6, Ink);
    Fill(CX - 2, CY - 2, 4, 4, White);
    if (bCanUse)
    {
        const TCHAR *Action = Prompt == 1   ? TEXT("Press button")
                              : Prompt == 2 ? TEXT("Pick up crate")
                              : Prompt == 3 ? TEXT("Put down")
                                            : TEXT("Place on pad");
        const FLinearColor Highlight = Prompt == 5 ? Live : Amber;
        Fill(CX - 13, CY - 1, 6, 2, Highlight);
        Fill(CX + 7, CY - 1, 6, 2, Highlight);
        Fill(CX - 96, CY + 65, 192, 48, Ink);
        Key(TEXT("E"), CX - 84, CY + 89, 28, Highlight);
        Print(Action, CX - 44, CY + 89, 14, White);
    }
    else if (Prompt >= 4 && Prompt <= 7)
    {
        const TCHAR *Hint = Prompt == 4   ? TEXT("Blocked. Move to a clear spot.")
                            : Prompt == 6 ? TEXT("Follow the cable to the switch.")
                                          : TEXT("Keep the pressure pad down.");
        Fill(CX - 178, CY + 65, 356, 48, Ink);
        Print(Hint, CX, CY + 89, 14, Prompt == 4 ? Amber : White, true);
    }
    else if (bShowMove)
    {
        const float Y = H - Margin - 24;
        Fill(CX - 179, Y - 24, 358, 48, Ink);
        Key(TEXT("W A S D"), CX - 166, Y, 79, White);
        Print(TEXT("Move"), CX - 75, Y, 13, White);
        Fill(CX - 9, Y - 11, 1, 22, Track);
        Key(TEXT("MOUSE"), CX + 14, Y, 76, White);
        Print(TEXT("Look"), CX + 103, Y, 13, White);
    }
}
