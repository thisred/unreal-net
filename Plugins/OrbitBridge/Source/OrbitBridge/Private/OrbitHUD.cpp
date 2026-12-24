#include "OrbitHUD.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Fonts/SlateFontInfo.h"
#include "GameFramework/PlayerController.h"
#include "OrbitActors.h"

static_assert(sizeof(FOrbitHudCommand) == 44 && sizeof(TCHAR) == 2);

namespace OrbitNative
{
static AOrbitHUD* ResolveHud(APlayerController* Player)
{
    if (!Player->IsLocalController()) return nullptr;
    auto* Hud = Cast<AOrbitHUD>(Player->GetHUD());
    return IsValid(Hud) && Hud->GetWorld() == Player->GetWorld() && Hud->GetOwningPlayerController() == Player ? Hud : nullptr;
}

int32 CDECL ReadHudSize(uint64 Key, int32* Width, int32* Height)
{
    if (!Width || !Height) return -2;
    // ResolveActor checks the active world, mount and game thread.
    auto* Player = Cast<APlayerController>(ResolveActor(Key));
    if (!Player) return -1;
    auto* Hud = ResolveHud(Player);
    if (!Hud) return 1;
    const FIntPoint Size = Hud->GetHudSize();
    *Width = Size.X;
    *Height = Size.Y;
    return 0;
}

int32 CDECL SubmitHud(uint64 Key, const FOrbitHudCommand* Data, int32 Count, const TCHAR* Text, int32 Length)
{
    auto* Player = Cast<APlayerController>(ResolveActor(Key));
    if (!Player) return -1;
    auto* Hud = ResolveHud(Player);
    if (!Hud) return 1;
    return Hud->SetFrame(Data, Count, Text, Length) ? 0 : -2;
}
}

FIntPoint AOrbitHUD::GetHudSize() const
{
    // Canvas is valid only during PostRender. Its per-player dimensions include split-screen.
    return LastSize;
}

void AOrbitHUD::SetFallbackMessage(const FString& Title, const FString& Detail)
{
    FallbackTitle = Title;
    FallbackDetail = Detail;
}

bool AOrbitHUD::SetFrame(const FOrbitHudCommand* Data, int32 Count, const TCHAR* Text, int32 Length)
{
    if (!IsInGameThread() || Count < 0 || Count > 2048 || Length < 0 || Length > 65536 ||
        (Count && !Data) || (Length && !Text)) return false;
    // Validate the entire replacement before overwriting a visible frame.
    for (int32 I = 0; I < Count; ++I)
    {
        const auto& C = Data[I];
        if (!FMath::IsFinite(C.X) || !FMath::IsFinite(C.Y) || !FMath::IsFinite(C.Width) || !FMath::IsFinite(C.Height) ||
            !FMath::IsFinite(C.R) || !FMath::IsFinite(C.G) || !FMath::IsFinite(C.B) || !FMath::IsFinite(C.A) ||
            C.Width <= 0 || C.Length < 0 || C.Offset < 0 || C.Length > Length - C.Offset || (C.Flags & ~7) ||
            (C.Length ? C.Width > 512 : C.Height <= 0)) return false;
    }
    Commands.Reset(Count);
    Characters.Reset(Length);
    if (Count) Commands.Append(Data, Count);
    if (Length) Characters.Append(Text, Length);
    return true;
}

void AOrbitHUD::DrawHUD()
{
    Super::DrawHUD();
    if (!Canvas || !Canvas->Canvas || !GEngine || Canvas->SizeX <= 0 || Canvas->SizeY <= 0) return;
    LastSize = FIntPoint(Canvas->SizeX, Canvas->SizeY);
    const auto Print = [this](FStringView Text, float X, float Y, float Points, FLinearColor Color, int32 Flags)
    {
        static const FName Bold(TEXT("Bold"));
        static const FName Regular(TEXT("Regular"));
        const FSlateFontInfo Font(UEngine::GetSmallFont(), Points, (Flags & 2) ? Bold : Regular);
        FCanvasTextStringViewItem Item(FVector2D(X, Y), Text, Font, Color);
        Item.bCentreX = (Flags & 1) != 0;
        Item.bCentreY = (Flags & 4) != 0;
        Canvas->DrawItem(Item);
    };
    if (!FallbackTitle.IsEmpty())
    {
        const float X = LastSize.X * .5f, Y = LastSize.Y * .5f;
        const float Scale = FMath::Clamp(FMath::Min(LastSize.X / 540.f, LastSize.Y / 720.f), .5f, 2.f);
        DrawRect(FLinearColor(0, 0, 0, .9f), X - 240 * Scale, Y - 44 * Scale, 480 * Scale, 88 * Scale);
        Print(FStringView(FallbackTitle), X, Y - (FallbackDetail.IsEmpty() ? 0.f : 14 * Scale), 18 * Scale, FLinearColor::White, 7);
        if (!FallbackDetail.IsEmpty())
            Print(FStringView(FallbackDetail), X, Y + 16 * Scale, 14 * Scale, FLinearColor::White, 5);
        return;
    }
    for (const auto& C : Commands)
    {
        const FLinearColor Color(C.R, C.G, C.B, C.A);
        if (C.Length)
            Print(FStringView(Characters.GetData() + C.Offset, C.Length), C.X, C.Y, C.Width, Color, C.Flags);
        else
            DrawRect(Color, C.X, C.Y, C.Width, C.Height);
    }
}
