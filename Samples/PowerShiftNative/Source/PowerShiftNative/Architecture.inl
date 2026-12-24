// Included in APowerLab::BuildArchitecture. Interior faces are in centimetres.
// Keep collision on continuous structural solids only. The painted skin, joints,
// signage and suspended services are instanced, non-blocking details.
const auto Paint = [](uint8 R, uint8 G, uint8 B)
{
    return FLinearColor::FromSRGBColor(FColor(R, G, B));
};
const FLinearColor Porcelain = Paint(225, 231, 228);
const FLinearColor Linen = Paint(206, 217, 217);
const FLinearColor Alloy = Paint(164, 182, 186);
const FLinearColor Nickel = Paint(115, 136, 144);
const FLinearColor SlateBlue = Paint(69, 89, 103);
const FLinearColor Marine = Paint(35, 55, 71);
const FLinearColor Graphite = Paint(24, 37, 49);
const FLinearColor Recess = Paint(11, 21, 30);
const FLinearColor Lamp = Paint(220, 248, 255);
const FLinearColor Ice = Paint(171, 214, 255);
const FLinearColor Sun = Paint(255, 238, 210);
const FLinearColor BayColors[] = {Paint(30, 117, 136), Paint(57, 84, 150), Paint(23, 110, 103)};

// Local wall coordinates. N faces into the lab, H points right as seen by the
// visitor. All structural faces are axis-aligned, even on the return walls.
const auto WallBlock = [&](FVector P, FVector N, float U, float Z, float Depth,
                           float Width, float Height, float Thickness,
                           FLinearColor Finish, bool Solid = false, float Emission = 0.f)
{
    const FVector H(N.Y, -N.X, 0);
    const FVector Dims = H.GetAbs() * Width + N.GetAbs() * Thickness + FVector(0, 0, Height);
    Box(P + H * U + N * Depth + FVector(0, 0, Z), Dims, Finish, Solid, Emission);
};

// A seamless physics floor under all rooms, including the door thresholds.
Box(FVector(2300, 0, -10), FVector(4600, 1200, 20), SlateBlue, true);
const auto Deck = [&](float Lo, float Hi, float HalfWidth, FLinearColor Finish)
{
    for (float X = Lo + 50; X < Hi; X += 100)
    {
        for (float Y = 50 - HalfWidth; Y < HalfWidth; Y += 100)
        {
            Box(FVector(X, Y, -.45), FVector(99.1, 99.1, 1), Finish);
        }
    }
};

// Recessed equipment bays occupy a few of the otherwise blank wall panels.
// The blind is tilted down so the top lip and the shadow gap read separately.
const auto Shutter = [&](FVector P, FVector N, float Span, float Z, float Height)
{
    WallBlock(P, N, 0, Z, 1, Span + 10, Height + 10, 2, Nickel);
    WallBlock(P, N, 0, Z, 2, Span, Height, 4, Recess);
    const int32 Rows = FMath::Max(3, FMath::RoundToInt((Height - 10) / 9.f));
    const float Pitch = (Height - 10) / Rows;
    for (int32 I = 0; I < Rows; ++I)
    {
        const float SlatZ = Z - Height * .5f + 5 + (I + .5f) * Pitch;
        Box(P + N * 5 + FVector(0, 0, SlatZ), FVector(6, Span - 12, Pitch * .46f),
            SlateBlue, false, 0, FRotator(-23, N.X > 0 ? 0 : N.X < 0 ? 180 : N.Y * 90, 0));
    }
    WallBlock(P, N, 0, Z, 6, 3, Height, 5, Graphite);
};

// Modular wall panels with a service skirting, recessed crown rail and screws.
const auto Wall = [&](FVector P, FVector N, float Span, int32 Panels, FLinearColor Stripe)
{
    const float Pitch = Span / Panels;
    WallBlock(P, N, 0, 200, -11, Span, 400, 20, Marine, true);
    WallBlock(P, N, 0, 14, 1, Span, 28, 5, Graphite);
    WallBlock(P, N, 0, 29, 1, Span, 2, 3, Nickel);
    WallBlock(P, N, 0, 324, 2, Span, 8, 9, Graphite);
    WallBlock(P, N, 0, 333, 2, Span, 3, 4, Stripe);
    for (int32 I = 0; I < Panels; ++I)
    {
        const float U = (I + .5f) * Pitch - Span * .5f;
        WallBlock(P, N, U, 73, -1, Pitch - 1.2f, 83, 2, Alloy);
        WallBlock(P, N, U, 218, -1, Pitch - 1.2f, 202, 2, I % 3 == 1 ? Porcelain : Linen);
        WallBlock(P, N, U, 368, -1, Pitch - 2, 62, 2, SlateBlue);
        WallBlock(P, N, U + Pitch * .5f - 9, 307, .45f, 3, 3, 1, Nickel);
        WallBlock(P, N, U + Pitch * .5f - 9, 126, .45f, 3, 3, 1, Nickel);
    }
};

// Tall perimeter walls. Alternate a recessed mechanical grille with a dark
// strip of observation glazing, interrupted by two substantial mullions.
const auto Side = [&](float Lo, float Hi, float HalfWidth, int32 Sign, int32 Index)
{
    const FVector P((Lo + Hi) * .5f, Sign * HalfWidth, 0);
    const FVector N(0, -Sign, 0);
    const FLinearColor Accent = BayColors[Index];
    Wall(P, N, Hi - Lo, FMath::RoundToInt((Hi - Lo) / 200.f), Accent);
    const bool Glass = (Index == 1) == (Sign > 0);
    if (Glass)
    {
        WallBlock(P, N, 0, 225, 2, 453, 134, 6, Graphite);
        WallBlock(P, N, 0, 225, 5, 436, 118, 6, Recess);
        for (int32 Pane = -1; Pane <= 1; ++Pane)
        {
            const float U = Pane * 146.f;
            WallBlock(P, N, U, 225, 8, 140, 110, 3, Marine);
            WallBlock(P, N, U, 262, 10, 140, 35, 2, SlateBlue);
            WallBlock(P, N, U, 239, 10, 140, 4, 2, Nickel);
            WallBlock(P, N, U, 185, 10, 140, 24, 2, Graphite);
        }
        WallBlock(P, N, 0, 158, 7, 456, 8, 18, Nickel);
        WallBlock(P, N, 0, 152, 7, 430, 3, 6, Accent);
    }
    else
    {
        // The third chamber's right wall lies inside the supply locker.
        const float UnitX = Index == 2 ? 3750.f : Lo + (Hi - Lo) * .55f;
        Shutter(FVector(UnitX, P.Y, 0), N, 162, 210, 113);
    }
    for (int32 Edge : {-1, 1})
    {
        const float U = Edge * ((Hi - Lo) * .5f - 90.f);
        WallBlock(P, N, U, 200, 3, 41, 400, 14, Graphite);
        WallBlock(P, N, U, 200, 8, 31, 370, 10, SlateBlue);
        WallBlock(P, N, U, 188, 14, 8, 219, 4, Recess);
        WallBlock(P, N, U, 188, 16, 4, 211, 2, Lamp, false, 2.4f);
        WallBlock(P, N, U, 57, 13, 31, 18, 4, Accent);
    }
};

// The light boxes share the 2 m ceiling grid. The centre line is deliberately
// dark so it does not compete with the signals running along the floor.
const auto Ceiling = [&](float Lo, float Hi, float HalfWidth)
{
    Box(FVector((Lo + Hi) / 2, 0, 410), FVector(Hi - Lo, HalfWidth * 2, 20), Graphite, true);
    for (float X = Lo + 100; X < Hi; X += 200)
    {
        Box(FVector(X, 0, 397), FVector(197, HalfWidth * 2 - 24, 6), SlateBlue);
        Box(FVector(X, 0, 392), FVector(184, 80, 5), Graphite);
        Box(FVector(X, 0, 388), FVector(164, 53, 4), Recess);
        for (int32 Sign : {-1, 1})
        {
            const float Y = Sign * (HalfWidth - 170.f);
            Box(FVector(X, Y, 391), FVector(177, 84, 10), Marine);
            Box(FVector(X, Y, 385), FVector(155, 65, 7), Graphite);
            Box(FVector(X, Y, 381), FVector(143, 51, 2), Lamp, false, 3.6f);
            Box(FVector(X, Y, 379), FVector(147, 3, 3), Nickel);
            Box(FVector(X, Sign * 119, 393), FVector(197, 137, 4), Alloy);
        }
    }
    for (int32 Sign : {-1, 1})
    {
        Box(FVector((Lo + Hi) / 2, Sign * (HalfWidth - 36.f), 379),
            FVector(Hi - Lo, 78, 22), Graphite, false, 0, FRotator(0, 0, Sign * 37));
        Box(FVector((Lo + Hi) / 2, Sign * (HalfWidth - 18.f), 352),
            FVector(Hi - Lo - 30, 7, 4), Ice, false, 1.6f);
    }
};

// The door leaf runs in a free slot centred on P. The front fascia is at
// depth 13, giving the powered symbols a flat, fixed backing to sit against.
const auto Frame = [&](FVector P, FVector N, float HalfOpening, FLinearColor Accent)
{
    WallBlock(P, N, 0, 330, 10, HalfOpening * 2 + 60, 140, 6, Graphite, true);
    WallBlock(P, N, 0, 330, -12, HalfOpening * 2 + 60, 140, 6, Marine, true);
    WallBlock(P, N, 0, 354, 14, HalfOpening * 2 + 54, 27, 8, SlateBlue);
    WallBlock(P, N, 0, 345, 18, HalfOpening * 2 + 35, 3, 2, Nickel);
    for (int32 S : {-1, 1})
    {
        const float U = S * (HalfOpening + 15);
        WallBlock(P, N, U, 170, 1, 30, 340, 25, Graphite, true);
        WallBlock(P, N, U, 152, 13, 19, 304, 7, SlateBlue);
        WallBlock(P, N, U, 170, 18, 10, 192, 5, Recess);
        WallBlock(P, N, U, 170, 20, 4, 177, 3, Lamp, false, 1.7f);
        WallBlock(P, N, U, 33, 16, 24, 62, 10, Marine);
        WallBlock(P, N, U, 49, 22, 24, 7, 3, Accent);
        WallBlock(P, N, U, 306, 17, 22, 8, 6, Accent);
    }
};

// Block lettering built from a few cut strips, readable at a distance and
// independent of the HUD font. Front-facing numbers always read in +Y.
const auto Station = [&](float X, float Y, int32 Index, const TCHAR* Nameplate)
{
    const auto Stroke = [&](float Y1, float Z1, float Y2, float Z2)
    {
        const float A = Y2 - Y1, B = Z2 - Z1;
        Box(FVector(X - 1, Y + (Y1 + Y2) / 2, 140 + (Z1 + Z2) / 2),
            FVector(1.3, FMath::Sqrt(A * A + B * B)+7.2f, 15),
            Marine, false, 0, FRotator(0, 0, -FMath::RadiansToDegrees(FMath::Atan2(B, A))));
    };
    Stroke(-71, 55, -34, 55);
    Stroke(-71, -55, -34, -55);
    Stroke(-82, -44, -82, 44);
    Stroke(-23, -44, -23, 44);
    for (int32 S : {-1, 1})
    {
        Stroke(-81, S * 44, -71, S * 54);
        Stroke(-24, S * 44, -34, S * 54);
    }
    if (Index == 0)
    {
        Stroke(43, -62, 43, 62);
        Stroke(11, 34, 39, 55);
    }
    else
    {
        Stroke(8, 55, 68, 55);
        Stroke(79, 11, 79, 44);
        Stroke(68, 54, 78, 44);
        Stroke(68, 1, 78, 11);
        Stroke(19, 0, 68, 0);
        if (Index == 1)
        {
            Stroke(19, -1, 9, -11);
            Stroke(8, -11, 8, -62);
            Stroke(16, -55, 86, -55);
        }
        else
        {
            Stroke(8, -55, 68, -55);
            Stroke(79, -11, 79, -44);
            Stroke(68, -1, 78, -11);
            Stroke(68, -54, 78, -44);
        }
    }
    Label(FVector(X - 2, Y, 228), 180, Nameplate, 16, Marine);
    Box(FVector(X - 1, Y, 57), FVector(1, 164, 3), BayColors[Index]);
};

const float BeginX[] = {0, 1500, 2800};
const float EndX[] = {1200, 2500, 4200};
const float HalfWidths[] = {500, 500, 600};
const FVector TowardEntry(-1, 0, 0);
const FVector TowardExit(1, 0, 0);
for (int32 Bay = 0; Bay < 3; ++Bay)
{
    const float Lo = BeginX[Bay], Hi = EndX[Bay], HW = HalfWidths[Bay];
    const FLinearColor Accent = BayColors[Bay];
    Deck(Lo, Hi, HW, Nickel);
    Ceiling(Lo, Hi, HW);
    for (int32 Sign : {-1, 1})
    {
        Side(Lo, Hi, HW, Sign, Bay);
        // Linear drain covers and painted border. Leave the centre clear for wires.
        const float Edge = Sign * (HW - 52.f);
        Box(FVector((Lo + Hi) / 2, Edge, .09), FVector(Hi - Lo - 6, 29, .07), Marine);
        Box(FVector((Lo + Hi) / 2, Edge - Sign * 31, .09), FVector(Hi - Lo - 6, 4, .07), Linen);
        for (float X = Lo + 50; X < Hi; X += 100)
        {
            Box(FVector(X, Edge, .16), FVector(87, 19, .08), SlateBlue);
            Box(FVector(X, Edge, .22), FVector(72, 4, .06), Graphite);
        }
        Wall(FVector(Hi, Sign * (HW + 120) / 2, 0), TowardEntry, HW - 120, 2, Accent);
        if (Bay != 0)
        {
            Wall(FVector(Lo, Sign * (HW + 150) / 2, 0), TowardExit, HW - 150, 2, Accent);
        }
        // The opening between rooms has a pale inner rim, unlike an active gate.
        if (Bay != 0)
        {
            Box(FVector(Lo + 3, Sign * 162, 150), FVector(13, 24, 300), Marine);
            Box(FVector(Lo + 10, Sign * 162, 140), FVector(5, 8, 220), Alloy);
        }
    }
    if (Bay == 0)
    {
        Wall(FVector(Lo, 0, 0), TowardExit, 1000, 5, Accent);
        Label(FVector(3, 0, 206), 0, TEXT("POWER  SHIFT"), 44, Marine);
        Box(FVector(1, 0, 157), FVector(2, 285, 4), Accent);
    }
    else
    {
        Box(FVector(Lo - 4, 0, 350), FVector(19, 300, 100), Marine, true);
        Box(FVector(Lo + 5, 0, 317), FVector(10, 348, 29), SlateBlue);
    }
    Frame(FVector(Hi, 0, 0), TowardEntry, 120, Accent);
    // Alternate large numerals and service panels to leave a visual rest behind B2.
    if (Bay == 0)
    {
        Shutter(FVector(Hi, -316, 0), TowardEntry, 184, 213, 107);
        Label(FVector(Hi - 2, 305, 190), 180, TEXT("01   /   AUTO"), 22, Marine);
    }
    else
    {
        const int32 MarkSide = Bay == 1 ? 1 : -1;
        const float MarkY = MarkSide * (HW + 148) / 2;
        Box(FVector(Hi - 2, MarkY, 163), FVector(5, 239, 302), Porcelain);
        Box(FVector(Hi - 3, MarkY + MarkSide * 126, 163), FVector(7, 13, 302), Accent);
        Station(Hi - 5, MarkY, Bay, Bay == 1 ? TEXT("SWITCH") : TEXT("WEIGHT"));
        Shutter(FVector(Hi, -MarkY, 0), TowardEntry, 162, 213, 102);
    }
    // Grazing light makes the lintel and the white door frame readable.
    Light(FVector(Hi - 195, 0, 300), Lamp, 3.4f, 470);
}

// 01. A long freestanding guide wall occludes the door but not the ceiling.
// The large mark and the inset double arrow are the first view at spawn.
Box(FVector(512.5, -175, 130), FVector(25, 650, 260), Graphite, true);
Box(FVector(497, -171, 130), FVector(7, 630, 226), Porcelain);
Box(FVector(496, -175, 252), FVector(10, 646, 13), Nickel);
Box(FVector(492, -175, 245), FVector(4, 620, 3), Lamp, false, 2.1f);
Box(FVector(492, -392, 130), FVector(4, 184, 226), SlateBlue);
Shutter(FVector(490, -392, 0), TowardEntry, 107, 148, 76);
Box(FVector(492, -293, 130), FVector(5, 14, 226), BayColors[0]);
Station(493, -167, 0, TEXT("POWER  SHIFT"));
Box(FVector(492, 39, 145), FVector(5, 202, 119), Marine);
Box(FVector(487, 39, 91), FVector(6, 202, 10), BayColors[0]);
for (int32 I = 0; I < 2; ++I)
{
    for (int32 S : {-1, 1})
    {
        Box(FVector(487, 13 + 57 * I, 147 + 16 * S), FVector(3, 58, 13),
            Lamp, false, 1.45f, FRotator(0, 0, S * 45));
    }
}
Box(FVector(512, 149, 130), FVector(28, 4, 237), BayColors[0]);
Box(FVector(512, 152, 130), FVector(6, 3, 197), Lamp, false, 1.9f);
for (int32 I = 0; I < 4; ++I)
{
    Box(FVector(527, -416 + 159 * I, 130), FVector(6, 157, 218), Linen);
}
Label(FVector(532, -151, 158), 0, TEXT("01    /    ENTRY"), 21, SlateBlue);
// Floor chevrons point diagonally across the second half of the chamber.
for (int32 ArrowIndex = 0; ArrowIndex < 2; ++ArrowIndex)
{
    const FVector Tip(754 + ArrowIndex * 30, 293 - ArrowIndex * 20, .16);
    for (int32 SideIndex : {-1, 1})
    {
        const FRotator R(0, -34 + SideIndex * 46, 0);
        Box(Tip - R.Vector() * 27, FVector(58, 10, .1), Porcelain, false, .26f, R);
    }
}
for (int32 S : {-1, 1})
{
    Box(FVector(902, 161 * S, .16), FVector(5, 72, .1), Linen);
    Box(FVector(938, 195 * S, .16), FVector(72, 5, .1), Linen);
}
Light(FVector(258, -153, 296), Sun, 3.1f, 532);
Light(FVector(470, 357, 283), Ice, 4.8f, 497);
Light(FVector(790, -235, 300), Lamp, 2.45f, 518);

// 02. An off-axis pool of warmer light singles out the first pedestal.
Light(FVector(1880, -300, 250), Sun, 4.4f, 468);
Light(FVector(1890, 239, 315), Ice, 2.8f, 546);
Light(FVector(2270, 337, 252), Sun, 2.3f, 435);

// 03. Low walls leave a full three metres clear for the pressure pad.
for (int32 S : {-1, 1})
{
    const float Y = S * 375.f;
    Box(FVector(3200, Y, 55), FVector(200, 450, 110), Marine, true);
    Box(FVector(3200, Y, 107), FVector(201, 449, 8), Alloy);
    for (int32 I = 0; I < 3; ++I)
    {
        const float TileY = S * (225 + 150 * I);
        Box(FVector(3200, TileY, 111), FVector(186, 146, 2), Linen);
        for (int32 Face : {-1, 1})
        {
            Box(FVector(3200 + Face * 101, TileY, 55), FVector(6, 146, 78), Porcelain);
        }
    }
    for (int32 Face : {-1, 1})
    {
        Box(FVector(3200 + Face * 104, S * 175, 56), FVector(6, 46, 87), BayColors[2]);
        Box(FVector(3200 + Face * 106, S * 171, 56), FVector(4, 5, 62), Lamp, false, 1.6f);
    }
    Box(FVector(3200, S * 156, 108), FVector(192, 13, 9), Graphite);
    Box(FVector(3200, S * 156, 113), FVector(177, 5, 2), Lamp, false, 1.5f);
}
// Storage cubicle. Shallow wings leave B3 a clean mounting surface in -Y.
const FVector LockerNormal(0, -1, 0);
for (int32 S : {-1, 1})
{
    const float WingX = 3750 + S * 150.f;
    Box(FVector(3750 + S * 190, 450, 200), FVector(20, 300, 400), Alloy, true);
    Box(FVector(WingX, 310, 200), FVector(100, 20, 400), Marine, true);
    Box(FVector(WingX + S * 13, 299, 157), FVector(68, 5, 278), Linen);
    Box(FVector(3750 + S * 196, 297, 175), FVector(8, 8, 350), BayColors[2]);
    Box(FVector(3750 + S * 201, 450, 50), FVector(5, 300, 94), Marine);
    Box(FVector(3750 + S * 203, 450, 302), FVector(7, 300, 14), BayColors[2]);
}
Frame(FVector(3750, 300, 0), LockerNormal, 100, BayColors[2]);
Box(FVector(3750, 450, 302), FVector(360, 262, 14), Graphite);
Box(FVector(3750, 450, 294), FVector(142, 104, 6), Sun, false, 3.2f);
Label(FVector(3545, 450, 209), 180, TEXT("SUPPLY"), 31, Marine);
Label(FVector(3750, 280, 356), -90, TEXT("STORAGE   /   03"), 15, Porcelain);
Light(FVector(3750, 449, 227), Sun, 4.2f, 282);
Light(FVector(3075, 206, 286), Lamp, 2.95f, 492);
Light(FVector(3200, -233, 308), Ice, 3.45f, 534);
Light(FVector(3579, 123, 254), Sun, 3.15f, 449);
Light(FVector(3792, -337, 302), Lamp, 3.2f, 518);

// Short decompression corridors. A warmer, narrower light rhythm distinguishes
// them from the large test bays. No extra line markings across the thresholds.
for (int32 I = 0; I < 3; ++I)
{
    const float From = EndX[I], Run = I < 2 ? 300.f : 400.f;
    const float CenterX = From + Run * .5f;
    Deck(From, From + Run, 150, SlateBlue);
    Box(FVector(CenterX, 0, 310), FVector(Run, 300, 20), Marine, true);
    for (int32 S : {-1, 1})
    {
        Box(FVector(CenterX, S * 160, 150), FVector(Run, 20, 300), Graphite, true);
        for (int32 J = 0; J < 3; ++J)
        {
            const float PanelX = From + Run * (J + .5f) / 3;
            Box(FVector(PanelX, S * 149, 172), FVector(Run / 3 - 6, 5, 194), SlateBlue);
            Box(FVector(PanelX, S * 145, 62), FVector(Run / 3 - 14, 4, 5), Sun, false, 2);
        }
        Box(FVector(CenterX, S * 148, 92), FVector(Run - 22, 8, 7), BayColors[I]);
    }
    Box(FVector(CenterX, 0, 297), FVector(51, 244, 12), Graphite);
    Box(FVector(CenterX, 0, 289), FVector(35, 224, 5), Sun, false, 3.2f);
    Light(FVector(CenterX, 0, 215), Sun, 1.85f, 300);
}
Box(FVector(4610, 0, 150), FVector(20, 300, 300), Marine, true);
Box(FVector(4596, 0, 160), FVector(10, 272, 216), Graphite);
Label(FVector(4588, 0, 193), 180, TEXT("03  /  03"), 37, Porcelain);
for (int32 I = -1; I <= 1; ++I)
{
    Box(FVector(4588, 61 * I, 133), FVector(5, 52, 9), Lamp, false, 2.6f);
}
