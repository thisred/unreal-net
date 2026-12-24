using Orbit.Bindings;

namespace PowerShiftManaged;

// Local coordinates in centimetres. Only continuous structural surfaces block movement.
internal sealed partial class FacilityLayout
{
    private static readonly FLinearColor Porcelain = Paint(225, 231, 228);
    private static readonly FLinearColor Linen = Paint(206, 217, 217);
    private static readonly FLinearColor Alloy = Paint(164, 182, 186);
    private static readonly FLinearColor Nickel = Paint(115, 136, 144);
    private static readonly FLinearColor SlateBlue = Paint(69, 89, 103);
    private static readonly FLinearColor Marine = Paint(35, 55, 71);
    private static readonly FLinearColor Graphite = Paint(24, 37, 49);
    private static readonly FLinearColor Recess = Paint(11, 21, 30);
    private static readonly FLinearColor Lamp = Paint(220, 248, 255);
    private static readonly FLinearColor Ice = Paint(171, 214, 255);
    private static readonly FLinearColor Sun = Paint(255, 238, 210);
    private static readonly FLinearColor[] BayColors = [Paint(30, 117, 136), Paint(57, 84, 150), Paint(23, 110, 103)];
    private static readonly FVector TowardEntry = new(-1, 0, 0);
    private static readonly FVector TowardExit = new(1, 0, 0);
    private static ReadOnlySpan<int> Signs => [-1, 1];

    // Use the same sRGB transfer constants as the engine's FLinearColor lookup table.
    private static FLinearColor Paint(byte r, byte g, byte b)
    {
        static float Linear(byte channel)
        {
            double x = channel / 255.0;
            return (float)(x <= 0.04045 ? x / 12.92 : Math.Pow(x / 1.055 + 0.0521327, 2.4));
        }
        return new(Linear(r), Linear(g), Linear(b));
    }

    private static FVector Abs(FVector v) => new(Math.Abs(v.X), Math.Abs(v.Y), Math.Abs(v.Z));
    private static int RoundToInt(float value) => (int)MathF.Floor(value + 0.5f);

    private void Build()
    {
        // A seamless physics floor under all rooms, including the door thresholds.
        Box(new(2300, 0, -10), new(4600, 1200, 20), SlateBlue, true);
        BuildBay(0, 0, 1200, 500);
        BuildBay(1, 1500, 2500, 500);
        BuildBay(2, 2800, 4200, 600);

        BuildEntry();

        // 02. An off-axis pool of warmer light singles out the first pedestal.
        Light(new(1880, -300, 250), Sun, 4.4f, 468);
        Light(new(1890, 239, 315), Ice, 2.8f, 546);
        Light(new(2270, 337, 252), Sun, 2.3f, 435);

        BuildWeightRoom();

        BuildCorridor(0, 1200, 300);
        BuildCorridor(1, 2500, 300);
        BuildCorridor(2, 4200, 400);
        Box(new(4610, 0, 150), new(20, 300, 300), Marine, true);
        Box(new(4596, 0, 160), new(10, 272, 216), Graphite);
        Label(new(4588, 0, 193), 180, "03  /  03", 37, Porcelain);
        for (int i = -1; i <= 1; ++i)
        {
            Box(new(4588, 61 * i, 133), new(5, 52, 9), Lamp, false, 2.6f);
        }
    }

    // The normal faces into the room. The horizontal axis points to the viewer's right.
    private void WallBlock(FVector p, FVector normal, float offset, float z, float depth,
        float width, float height, float thickness,
        FLinearColor finish, bool solid = false, float emission = 0f)
    {
        FVector horizontal = new(normal.Y, -normal.X, 0);
        FVector size = Abs(horizontal) * width + Abs(normal) * thickness + new FVector(0, 0, height);
        Box(p + horizontal * offset + normal * depth + new FVector(0, 0, z), size, finish, solid, emission);
    }

    private void FloorTiles(float startX, float endX, float halfWidth, FLinearColor finish)
    {
        for (float x = startX + 50; x < endX; x += 100)
        {
            for (float y = 50 - halfWidth; y < halfWidth; y += 100)
            {
                Box(new(x, y, -0.45), new(99.1, 99.1, 1), finish);
            }
        }
    }

    // Recessed equipment bays occupy a few of the otherwise blank wall panels.
    // The blind is tilted down so the top lip and the shadow gap read separately.
    private void Shutter(FVector p, FVector normal, float span, float z, float height)
    {
        WallBlock(p, normal, 0, z, 1, span + 10, height + 10, 2, Nickel);
        WallBlock(p, normal, 0, z, 2, span, height, 4, Recess);
        int rows = Math.Max(3, RoundToInt((height - 10) / 9f));
        float pitch = (height - 10) / rows;
        for (int i = 0; i < rows; ++i)
        {
            float slatZ = z - height * 0.5f + 5 + (i + 0.5f) * pitch;
            Box(p + normal * 5 + new FVector(0, 0, slatZ), new(6, span - 12, pitch * 0.46f),
                SlateBlue, false, 0, new(-23, normal.X > 0 ? 0 : normal.X < 0 ? 180 : normal.Y * 90, 0));
        }
        WallBlock(p, normal, 0, z, 6, 3, height, 5, Graphite);
    }

    // Modular wall panels with a service skirting, recessed crown rail and screws.
    private void Wall(FVector p, FVector normal, float span, int panels, FLinearColor stripe)
    {
        float pitch = span / panels;
        WallBlock(p, normal, 0, 200, -11, span, 400, 20, Marine, true);
        WallBlock(p, normal, 0, 14, 1, span, 28, 5, Graphite);
        WallBlock(p, normal, 0, 29, 1, span, 2, 3, Nickel);
        WallBlock(p, normal, 0, 324, 2, span, 8, 9, Graphite);
        WallBlock(p, normal, 0, 333, 2, span, 3, 4, stripe);
        for (int i = 0; i < panels; ++i)
        {
            float offset = (i + 0.5f) * pitch - span * 0.5f;
            WallBlock(p, normal, offset, 73, -1, pitch - 1.2f, 83, 2, Alloy);
            WallBlock(p, normal, offset, 218, -1, pitch - 1.2f, 202, 2, i % 3 == 1 ? Porcelain : Linen);
            WallBlock(p, normal, offset, 368, -1, pitch - 2, 62, 2, SlateBlue);
            WallBlock(p, normal, offset + pitch * 0.5f - 9, 307, 0.45f, 3, 3, 1, Nickel);
            WallBlock(p, normal, offset + pitch * 0.5f - 9, 126, 0.45f, 3, 3, 1, Nickel);
        }
    }

    // Tall perimeter walls. Alternate a recessed mechanical grille with a dark
    // strip of observation glazing, interrupted by two substantial mullions.
    private void SideWall(float startX, float endX, float halfWidth, int sign, int index)
    {
        FVector p = new((startX + endX) * 0.5f, sign * halfWidth, 0);
        FVector normal = new(0, -sign, 0);
        FLinearColor accent = BayColors[index];
        Wall(p, normal, endX - startX, RoundToInt((endX - startX) / 200f), accent);
        bool glass = (index == 1) == (sign > 0);
        if (glass)
        {
            WallBlock(p, normal, 0, 225, 2, 453, 134, 6, Graphite);
            WallBlock(p, normal, 0, 225, 5, 436, 118, 6, Recess);
            for (int pane = -1; pane <= 1; ++pane)
            {
                float offset = pane * 146f;
                WallBlock(p, normal, offset, 225, 8, 140, 110, 3, Marine);
                WallBlock(p, normal, offset, 262, 10, 140, 35, 2, SlateBlue);
                WallBlock(p, normal, offset, 239, 10, 140, 4, 2, Nickel);
                WallBlock(p, normal, offset, 185, 10, 140, 24, 2, Graphite);
            }
            WallBlock(p, normal, 0, 158, 7, 456, 8, 18, Nickel);
            WallBlock(p, normal, 0, 152, 7, 430, 3, 6, accent);
        }
        else
        {
            // The third chamber's right wall lies inside the supply locker.
            float unitX = index == 2 ? 3750f : startX + (endX - startX) * 0.55f;
            Shutter(new(unitX, p.Y, 0), normal, 162, 210, 113);
        }
        foreach (int edge in Signs)
        {
            float offset = edge * ((endX - startX) * 0.5f - 90f);
            WallBlock(p, normal, offset, 200, 3, 41, 400, 14, Graphite);
            WallBlock(p, normal, offset, 200, 8, 31, 370, 10, SlateBlue);
            WallBlock(p, normal, offset, 188, 14, 8, 219, 4, Recess);
            WallBlock(p, normal, offset, 188, 16, 4, 211, 2, Lamp, false, 2.4f);
            WallBlock(p, normal, offset, 57, 13, 31, 18, 4, accent);
        }
    }

    // The light boxes share the 2 m ceiling grid. The centre line is deliberately
    // dark so it does not compete with the signals running along the floor.
    private void Ceiling(float startX, float endX, float halfWidth)
    {
        Box(new((startX + endX) / 2, 0, 410), new(endX - startX, halfWidth * 2, 20), Graphite, true);
        for (float x = startX + 100; x < endX; x += 200)
        {
            Box(new(x, 0, 397), new(197, halfWidth * 2 - 24, 6), SlateBlue);
            Box(new(x, 0, 392), new(184, 80, 5), Graphite);
            Box(new(x, 0, 388), new(164, 53, 4), Recess);
            foreach (int sign in Signs)
            {
                float y = sign * (halfWidth - 170f);
                Box(new(x, y, 391), new(177, 84, 10), Marine);
                Box(new(x, y, 385), new(155, 65, 7), Graphite);
                Box(new(x, y, 381), new(143, 51, 2), Lamp, false, 3.6f);
                Box(new(x, y, 379), new(147, 3, 3), Nickel);
                Box(new(x, sign * 119, 393), new(197, 137, 4), Alloy);
            }
        }
        foreach (int sign in Signs)
        {
            Box(new((startX + endX) / 2, sign * (halfWidth - 36f), 379),
                new(endX - startX, 78, 22), Graphite, false, 0, new(0, 0, sign * 37));
            Box(new((startX + endX) / 2, sign * (halfWidth - 18f), 352),
                new(endX - startX - 30, 7, 4), Ice, false, 1.6f);
        }
    }

    // The door leaf runs in a free slot centred on p. The front fascia is at
    // depth 13, giving the powered symbols a flat, fixed backing to sit against.
    private void DoorFrame(FVector p, FVector normal, float halfOpening, FLinearColor accent)
    {
        WallBlock(p, normal, 0, 330, 10, halfOpening * 2 + 60, 140, 6, Graphite, true);
        WallBlock(p, normal, 0, 330, -12, halfOpening * 2 + 60, 140, 6, Marine, true);
        WallBlock(p, normal, 0, 354, 14, halfOpening * 2 + 54, 27, 8, SlateBlue);
        WallBlock(p, normal, 0, 345, 18, halfOpening * 2 + 35, 3, 2, Nickel);
        foreach (int sign in Signs)
        {
            float offset = sign * (halfOpening + 15);
            WallBlock(p, normal, offset, 170, 1, 30, 340, 25, Graphite, true);
            WallBlock(p, normal, offset, 152, 13, 19, 304, 7, SlateBlue);
            WallBlock(p, normal, offset, 170, 18, 10, 192, 5, Recess);
            WallBlock(p, normal, offset, 170, 20, 4, 177, 3, Lamp, false, 1.7f);
            WallBlock(p, normal, offset, 33, 16, 24, 62, 10, Marine);
            WallBlock(p, normal, offset, 49, 22, 24, 7, 3, accent);
            WallBlock(p, normal, offset, 306, 17, 22, 8, 6, accent);
        }
    }

    // Block lettering built from a few cut strips, readable at a distance and
    // independent of the HUD font. Front-facing numbers always read in +Y.
    private void StationSign(float x, float y, int index, string nameplate)
    {
        void Stroke(float y1, float z1, float y2, float z2)
        {
            float dy = y2 - y1, dz = z2 - z1;
            float roll = -MathF.Atan2(dz, dy) * (180f / MathF.PI);
            Box(new(x - 1, y + (y1 + y2) / 2, 140 + (z1 + z2) / 2),
                new(1.3, MathF.Sqrt(dy * dy + dz * dz) + 7.2f, 15),
                Marine, false, 0, new(0, 0, roll));
        }

        Stroke(-71, 55, -34, 55);
        Stroke(-71, -55, -34, -55);
        Stroke(-82, -44, -82, 44);
        Stroke(-23, -44, -23, 44);
        foreach (int sign in Signs)
        {
            Stroke(-81, sign * 44, -71, sign * 54);
            Stroke(-24, sign * 44, -34, sign * 54);
        }
        if (index == 0)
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
            if (index == 1)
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
        Label(new(x - 2, y, 228), 180, nameplate, 16, Marine);
        Box(new(x - 1, y, 57), new(1, 164, 3), BayColors[index]);
    }

    private void BuildBay(int bay, float startX, float endX, float halfWidth)
    {
        FLinearColor accent = BayColors[bay];
        FloorTiles(startX, endX, halfWidth, Nickel);
        Ceiling(startX, endX, halfWidth);
        foreach (int sign in Signs)
        {
            SideWall(startX, endX, halfWidth, sign, bay);
            // Linear drain covers and painted border. Leave the centre clear for wires.
            float edge = sign * (halfWidth - 52f);
            Box(new((startX + endX) / 2, edge, 0.09), new(endX - startX - 6, 29, 0.07), Marine);
            Box(new((startX + endX) / 2, edge - sign * 31, 0.09), new(endX - startX - 6, 4, 0.07), Linen);
            for (float x = startX + 50; x < endX; x += 100)
            {
                Box(new(x, edge, 0.16), new(87, 19, 0.08), SlateBlue);
                Box(new(x, edge, 0.22), new(72, 4, 0.06), Graphite);
            }
            Wall(new(endX, sign * (halfWidth + 120) / 2, 0), TowardEntry, halfWidth - 120, 2, accent);
            if (bay != 0)
            {
                Wall(new(startX, sign * (halfWidth + 150) / 2, 0), TowardExit, halfWidth - 150, 2, accent);
                // A pale inner rim marks the opening between rooms.
                Box(new(startX + 3, sign * 162, 150), new(13, 24, 300), Marine);
                Box(new(startX + 10, sign * 162, 140), new(5, 8, 220), Alloy);
            }
        }
        if (bay == 0)
        {
            Wall(new(startX, 0, 0), TowardExit, 1000, 5, accent);
            Label(new(3, 0, 206), 0, "POWER  SHIFT", 44, Marine);
            Box(new(1, 0, 157), new(2, 285, 4), accent);
        }
        else
        {
            Box(new(startX - 4, 0, 350), new(19, 300, 100), Marine, true);
            Box(new(startX + 5, 0, 317), new(10, 348, 29), SlateBlue);
        }
        DoorFrame(new(endX, 0, 0), TowardEntry, 120, accent);
        // Alternate large numerals and service panels to leave a visual rest behind B2.
        if (bay == 0)
        {
            Shutter(new(endX, -316, 0), TowardEntry, 184, 213, 107);
            Label(new(endX - 2, 305, 190), 180, "01   /   AUTO", 22, Marine);
        }
        else
        {
            int markSide = bay == 1 ? 1 : -1;
            float markY = markSide * (halfWidth + 148) / 2;
            Box(new(endX - 2, markY, 163), new(5, 239, 302), Porcelain);
            Box(new(endX - 3, markY + markSide * 126, 163), new(7, 13, 302), accent);
            StationSign(endX - 5, markY, bay, bay == 1 ? "SWITCH" : "WEIGHT");
            Shutter(new(endX, -markY, 0), TowardEntry, 162, 213, 102);
        }
        // Grazing light makes the lintel and the white door frame readable.
        Light(new(endX - 195, 0, 300), Lamp, 3.4f, 470);
    }

    private void BuildEntry()
    {
        // 01. A freestanding guide wall hides the door and leaves the ceiling visible.
        // The large mark and the inset double arrow are the first view at spawn.
        Box(new(512.5, -175, 130), new(25, 650, 260), Graphite, true);
        Box(new(497, -171, 130), new(7, 630, 226), Porcelain);
        Box(new(496, -175, 252), new(10, 646, 13), Nickel);
        Box(new(492, -175, 245), new(4, 620, 3), Lamp, false, 2.1f);
        Box(new(492, -392, 130), new(4, 184, 226), SlateBlue);
        Shutter(new(490, -392, 0), TowardEntry, 107, 148, 76);
        Box(new(492, -293, 130), new(5, 14, 226), BayColors[0]);
        StationSign(493, -167, 0, "POWER  SHIFT");
        Box(new(492, 39, 145), new(5, 202, 119), Marine);
        Box(new(487, 39, 91), new(6, 202, 10), BayColors[0]);
        for (int i = 0; i < 2; ++i)
        {
            foreach (int sign in Signs)
            {
                Box(new(487, 13 + 57 * i, 147 + 16 * sign), new(3, 58, 13),
                    Lamp, false, 1.45f, new(0, 0, sign * 45));
            }
        }
        Box(new(512, 149, 130), new(28, 4, 237), BayColors[0]);
        Box(new(512, 152, 130), new(6, 3, 197), Lamp, false, 1.9f);
        for (int i = 0; i < 4; ++i)
        {
            Box(new(527, -416 + 159 * i, 130), new(6, 157, 218), Linen);
        }
        Label(new(532, -151, 158), 0, "01    /    ENTRY", 21, SlateBlue);
        // Floor chevrons point diagonally across the second half of the chamber.
        for (int arrowIndex = 0; arrowIndex < 2; ++arrowIndex)
        {
            FVector tip = new(754 + arrowIndex * 30, 293 - arrowIndex * 20, 0.16);
            foreach (int sideIndex in Signs)
            {
                FRotator rotation = new(0, -34 + sideIndex * 46, 0);
                Box(tip - rotation.Vector() * 27, new(58, 10, 0.1), Porcelain, false, 0.26f, rotation);
            }
        }
        foreach (int sign in Signs)
        {
            Box(new(902, 161 * sign, 0.16), new(5, 72, 0.1), Linen);
            Box(new(938, 195 * sign, 0.16), new(72, 5, 0.1), Linen);
        }
        Light(new(258, -153, 296), Sun, 3.1f, 532);
        Light(new(470, 357, 283), Ice, 4.8f, 497);
        Light(new(790, -235, 300), Lamp, 2.45f, 518);
    }

    private void BuildWeightRoom()
    {
        // 03. Low walls leave a full three metres clear for the pressure pad.
        foreach (int sign in Signs)
        {
            float y = sign * 375f;
            Box(new(3200, y, 55), new(200, 450, 110), Marine, true);
            Box(new(3200, y, 107), new(201, 449, 8), Alloy);
            for (int i = 0; i < 3; ++i)
            {
                float tileY = sign * (225 + 150 * i);
                Box(new(3200, tileY, 111), new(186, 146, 2), Linen);
                foreach (int face in Signs)
                {
                    Box(new(3200 + face * 101, tileY, 55), new(6, 146, 78), Porcelain);
                }
            }
            foreach (int face in Signs)
            {
                Box(new(3200 + face * 104, sign * 175, 56), new(6, 46, 87), BayColors[2]);
                Box(new(3200 + face * 106, sign * 171, 56), new(4, 5, 62), Lamp, false, 1.6f);
            }
            Box(new(3200, sign * 156, 108), new(192, 13, 9), Graphite);
            Box(new(3200, sign * 156, 113), new(177, 5, 2), Lamp, false, 1.5f);
        }

        // Storage cubicle. Shallow wings leave B3 a clean mounting surface in -Y.
        FVector lockerNormal = new(0, -1, 0);
        foreach (int sign in Signs)
        {
            float wingX = 3750 + sign * 150f;
            Box(new(3750 + sign * 190, 450, 200), new(20, 300, 400), Alloy, true);
            Box(new(wingX, 310, 200), new(100, 20, 400), Marine, true);
            Box(new(wingX + sign * 13, 299, 157), new(68, 5, 278), Linen);
            Box(new(3750 + sign * 196, 297, 175), new(8, 8, 350), BayColors[2]);
            Box(new(3750 + sign * 201, 450, 50), new(5, 300, 94), Marine);
            Box(new(3750 + sign * 203, 450, 302), new(7, 300, 14), BayColors[2]);
        }
        DoorFrame(new(3750, 300, 0), lockerNormal, 100, BayColors[2]);
        Box(new(3750, 450, 302), new(360, 262, 14), Graphite);
        Box(new(3750, 450, 294), new(142, 104, 6), Sun, false, 3.2f);
        Label(new(3545, 450, 209), 180, "SUPPLY", 31, Marine);
        Label(new(3750, 280, 356), -90, "STORAGE   /   03", 15, Porcelain);
        Light(new(3750, 449, 227), Sun, 4.2f, 282);
        Light(new(3075, 206, 286), Lamp, 2.95f, 492);
        Light(new(3200, -233, 308), Ice, 3.45f, 534);
        Light(new(3579, 123, 254), Sun, 3.15f, 449);
        Light(new(3792, -337, 302), Lamp, 3.2f, 518);
    }

    // Short decompression corridors. A warmer, narrower light rhythm distinguishes
    // them from the large test bays. No extra line markings across the thresholds.
    private void BuildCorridor(int bay, float startX, float run)
    {
        float centerX = startX + run * 0.5f;
        FloorTiles(startX, startX + run, 150, SlateBlue);
        Box(new(centerX, 0, 310), new(run, 300, 20), Marine, true);
        foreach (int sign in Signs)
        {
            Box(new(centerX, sign * 160, 150), new(run, 20, 300), Graphite, true);
            for (int panel = 0; panel < 3; ++panel)
            {
                float panelX = startX + run * (panel + 0.5f) / 3;
                Box(new(panelX, sign * 149, 172), new(run / 3 - 6, 5, 194), SlateBlue);
                Box(new(panelX, sign * 145, 62), new(run / 3 - 14, 4, 5), Sun, false, 2);
            }
            Box(new(centerX, sign * 148, 92), new(run - 22, 8, 7), BayColors[bay]);
        }
        Box(new(centerX, 0, 297), new(51, 244, 12), Graphite);
        Box(new(centerX, 0, 289), new(35, 224, 5), Sun, false, 3.2f);
        Light(new(centerX, 0, 215), Sun, 1.85f, 300);
    }
}
