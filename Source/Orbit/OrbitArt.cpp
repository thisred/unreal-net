#include "OrbitPanel.h"

#include "Components/Button.h"
#include "Rendering/DrawElements.h"

int32 UOrbitPanel::NativePaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
                               FSlateWindowElementList& Elements, int32 LayerId, const FWidgetStyle& Style,
                               bool bParentEnabled) const
{
    const int32 Layer = Super::NativePaint(Args, Geometry, Culling, Elements, LayerId, Style, bParentEnabled) + 1;
    const FVector2f Shift = FVector2f(Geometry.GetLocalSize()) * .5f - FVector2f(640, 360);
    const FPaintGeometry Space = Geometry.ToPaintGeometry(FSlateLayoutTransform(Shift));
    const FLinearColor Accent = Scan ? Scan->GetBackgroundColor() : FLinearColor::White;
    const FLinearColor Edge = FLinearColor::FromSRGBColor(FColor(37, 63, 84));
    const FLinearColor Sky = FLinearColor::FromSRGBColor(FColor(132, 185, 228));
    const FLinearColor Star = FLinearColor::FromSRGBColor(FColor(225, 246, 255));
    const FLinearColor Gold = FLinearColor::FromSRGBColor(FColor(255, 189, 114));
    constexpr float Turn = UE_TWO_PI;
    const FVector2f Center(340, 356);
    auto Stroke = [&](TArray<FVector2f> Points, FLinearColor Tint, float Width) {
        FSlateDrawElement::MakeLines(Elements, Layer, Space, MoveTemp(Points), ESlateDrawEffect::None, Tint, true,
                                     Width);
    };
    auto Line = [&](FVector2f A, FVector2f B, FLinearColor Tint, float Width = 1.f) { Stroke({A, B}, Tint, Width); };
    auto Polar = [](float Angle, float Radius) { return FVector2f(FMath::Sin(Angle), -FMath::Cos(Angle)) * Radius; };
    auto Arc = [&](FVector2f At, float Radius, float Start, float Span, FLinearColor Tint, float Width) {
        TArray<FVector2f> Points;
        const int32 Steps = FMath::Max(8, FMath::CeilToInt(Span * FMath::Sqrt(Radius) * 1.7f));
        Points.Reserve(Steps + 1);
        for (int32 I = 0; I <= Steps; ++I)
        {
            Points.Add(At + Polar(Start + Span * I / Steps, Radius));
        }
        Stroke(MoveTemp(Points), Tint, Width);
    };
    auto Light = [&](FVector2f At, float Radius, FLinearColor Tint) {
        Arc(At, 2.2f * Radius, 0, Turn, Tint.CopyWithNewOpacity(.08f), 4.f * Radius);
        Arc(At, .6f * Radius, 0, Turn, Tint, 1.3f * Radius);
    };

    Line({74, 94}, {1206, 94}, Edge);
    Line({74, 625}, {1206, 625}, Edge);
    Line({265, 36}, {265, 64}, Edge);
    Line({631, 137}, {631, 567}, Edge);
    Line({703, 241}, {1184, 241}, Edge);
    Line({984, 278}, {984, 371}, Edge);
    Line({704, 142}, {717, 142}, Accent, 3);
    Light({709, 451}, 3.f, Accent);
    for (int32 I = 0; I < 4; ++I)
    {
        const float X = 1180.f + I * 8.f;
        Line({X, 56}, {X, 51.f - 3.f * I}, Accent, 4.f);
    }
    for (int32 I = 0; I < 64; ++I)
    {
        const float X = 211.f + 5.f * I;
        const float Wave = FMath::Sin(I * .41f - Elapsed * 1.7f) * FMath::Cos(I * .8f + Elapsed);
        const float H = 1.3f + 10.f * FMath::Abs(Wave);
        Line({X, 665.f - H}, {X, 665.f + H}, Accent.CopyWithNewOpacity(.23f + H * .055f), 2.f);
    }

    const FVector2f Axis(.8660254f, -.5f);
    const FVector2f Normal(.5f, .8660254f);
    auto OrbitPoint = [&](FVector2f At, float A, float B, float Angle) {
        return At + Axis * (A * FMath::Cos(Angle)) + Normal * (B * FMath::Sin(Angle));
    };
    auto Ellipse = [&](FVector2f At, float A, float B, FLinearColor Tint, float Width) {
        TArray<FVector2f> Points;
        Points.Reserve(121);
        for (int32 I = 0; I <= 120; ++I)
        {
            Points.Add(OrbitPoint(At, A, B, I * Turn / 120.f));
        }
        Stroke(MoveTemp(Points), Tint, Width);
    };
    const FVector2f Logo(89, 48);
    Arc(Logo, 13.f, 0, Turn, Star, 2.6f);
    Ellipse(Logo, 22.f, 5.5f, Accent, 2.f);
    Light(Logo + Axis * 22.f, 2.f, Accent);

    constexpr float Radius = 200.f;
    for (int32 I = 0; I < 8; ++I)
    {
        Arc(Center, Radius - 13.f - I * 25.f, 0, Turn, Sky.CopyWithNewOpacity(.025f + .004f * I), 25.5f);
    }
    for (int32 I = -7; I <= 7; ++I)
    {
        const float Distance = I * 25.f;
        const float End = FMath::Sqrt(Radius * Radius - Distance * Distance);
        const FLinearColor Grid = I == 0 ? Edge : Sky.CopyWithNewOpacity(.09f);
        Line(Center + FVector2f(-End, Distance), Center + FVector2f(End, Distance), Grid);
        Line(Center + FVector2f(Distance, -End), Center + FVector2f(Distance, End), Grid);
    }
    for (int32 I = 1; I <= 4; ++I)
    {
        Arc(Center, 50.f * I, 0, Turn, Sky.CopyWithNewOpacity(I == 4 ? .53f : .23f), 1.f);
    }
    for (int32 I = 0; I < 144; ++I)
    {
        const float Angle = Turn * I / 144.f;
        const bool bMajor = I % 12 == 0;
        const float End = bMajor ? 222.f : (I % 3 == 0 ? 215.f : 211.f);
        Line(Center + Polar(Angle, 207), Center + Polar(Angle, End), bMajor ? Accent : Sky.CopyWithNewOpacity(.46f),
             bMajor ? 2.f : 1.f);
    }

    FRandomStream SkyMap(8273);
    for (int32 I = 0; I < 160; ++I)
    {
        const float Angle = SkyMap.FRand() * Turn;
        const FVector2f Point = Center + Polar(Angle, 197.f * FMath::Sqrt(SkyMap.FRand()));
        const float Brightness = .42f + .25f * FMath::Sin(I * 2.74f + Elapsed * .8f);
        Line(Point, Point + FVector2f(.8f, 0), Star.CopyWithNewOpacity(Brightness), I % 6 == 0 ? 2.4f : 1.2f);
    }
    const float Sweep = Elapsed * .53f + 1.02f;
    for (int32 I = 1; I <= 172; ++I)
    {
        const float Fraction = I / 172.f;
        const float Angle = Sweep - 1.04f * (1.f - Fraction);
        Line(Center + Polar(Angle, 20), Center + Polar(Angle, Radius),
             Accent.CopyWithNewOpacity(.24f * Fraction * Fraction), 1.3f);
    }
    Line(Center, Center + Polar(Sweep, Radius), Accent, 1.6f);
    Arc(Center, Radius, Sweep - .19f, .19f, Accent, 3.f);

    Ellipse(Center, 169, 83, Sky.CopyWithNewOpacity(.58f), 1.f);
    Ellipse(Center, 111, 53, Sky.CopyWithNewOpacity(.37f), 1.f);
    const FVector2f Beacon = OrbitPoint(Center, 169, 83, Elapsed * .14f + 2.69f);
    const FVector2f Satellite = OrbitPoint(Center, 111, 53, .34f - Elapsed * .25f);
    Light(Beacon, 3.5f, Gold);
    Light(Satellite, 3.f, Accent);
    const float Pulse = FMath::Frac(Elapsed * .65f);
    Arc(Beacon, 8 + Pulse * 14, 0, Turn, Gold.CopyWithNewOpacity(1.f - Pulse), 1.4f);
    for (int32 I = 0; I < 4; ++I)
    {
        const float Angle = I * Turn / 4.f;
        Arc(Center, 26.f, Angle + .20f, 1.17f, Accent, 1.8f);
        Arc(Center, 198.f, Angle + .32f, .32f, Accent.CopyWithNewOpacity(.7f), 3.f);
        Line(Center + Polar(Angle, 7), Center + Polar(Angle, 19), Star, 1.4f);
    }
    Light(Center, 4.5f, Star);
    if (bShowPreview)
    {
        const FVector2f Size(290.f, 290.f);
        const auto Preview = Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(Shift + Center - Size * .5f));
        FSlateDrawElement::MakeBox(Elements, Layer + 1, Preview, &PreviewBrush);
        return Layer + 1;
    }
    return Layer;
}
