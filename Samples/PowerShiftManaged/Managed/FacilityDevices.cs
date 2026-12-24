using Orbit.Bindings;

namespace PowerShiftManaged;

internal sealed partial class FacilityLayout
{
    internal enum PartKind : byte { Pivot, Box, Cylinder, Button }

    // Parents precede their children. A parent of -1 attaches to the lab root.
    // Sizes are local centimetres, with half extents for button query volumes.
    internal readonly record struct Device(PartKind Kind, int Parent, FVector Position, FRotator Rotation,
        FVector Size, Finish Material, bool Solid, bool Hidden, string Tag);
    internal readonly List<Device> Devices = [];

    private static readonly FLinearColor Ink = new(.018f, .032f, .047f);
    private static readonly FLinearColor Dark = new(.045f, .085f, .11f);
    private static readonly FLinearColor White = new(.78f, .82f, .81f);
    private static readonly FLinearColor Steel = new(.29f, .39f, .43f);
    private static readonly FLinearColor Orange = new(1, .22f, .018f);
    private static readonly FLinearColor Idle = new(.25f, .35f, .39f);

    private void BuildDevices()
    {
        BuildGate(0, new(1200, 0, 0));
        BuildGate(1, new(2500, 0, 0));
        BuildGate(2, new(4200, 0, 0));
        BuildGate(3, new(3750, 300, 0));
        BuildSwitch(0, new(2100, -250, 115));
        BuildSwitch(1, new(3600, 285, 115));

        Cable(0, [new(2100, -250, 1), new(2100, -100, 1), new(2484, -100, 1)]);
        Cable(1, [new(3600, 265, 1), new(3660, 265, 1), new(3660, 299, 1)]);
        Cable(2, [new(3300, -117, 1), new(4184, -117, 1)]);

        BuildPad();
        BuildCrate();
    }

    private int Pivot(FVector position, FRotator rotation = default, string tag = "", int parent = -1)
    {
        Devices.Add(new(PartKind.Pivot, parent, position, rotation, default, default, false, false, tag));
        return Devices.Count - 1;
    }

    private int Part(int parent, FVector position, FVector size, FLinearColor color, bool solid = false,
        float glow = 0, FRotator rotation = default, bool hidden = false, string tag = "")
    {
        Devices.Add(new(PartKind.Box, parent, position, rotation, size, new(color, glow), solid, hidden, tag));
        return Devices.Count - 1;
    }

    private void Disc(int parent, double x, double diameter, double depth, FLinearColor color,
        float glow = 0, string tag = "")
    {
        Devices.Add(new(PartKind.Cylinder, parent, new(x, 0, 0), new(90, 0, 0),
            new(diameter, diameter, depth), new(color, glow), false, false, tag));
    }

    private void BuildGate(int index, FVector position)
    {
        bool grid = index == 3;
        int span = grid ? 200 : 240;
        FRotator rotation = new(0, grid ? 90 : 0, 0);
        int door = Pivot(position, rotation, $"PowerShift.Gate.{index}");
        // One continuous collision surface also blocks the gaps between locker bars.
        Part(door, new(0, 0, 130), new(10, span, 260), Steel, solid: true, hidden: grid);
        if (grid)
        {
            for (int k = -4; k <= 4; ++k)
                Part(door, new(0, k * 22, 130), new(9, 6, 258), Dark);
            foreach (int z in (ReadOnlySpan<int>)[8, 224, 250])
                Part(door, new(0, 0, z), new(11, 200, 12), Steel);
        }
        else
        {
            foreach (int s in Signs)
            {
                Part(door, new(-5.5, s * 58, 142), new(1.5, 112, 211), White);
                Part(door, new(-6, s * 72, 70), new(2, 76, 10), Dark);
                Part(door, new(-6, s * 104, 146), new(2, 6, 114), Steel);
                Part(door, new(-6, s * 105, 42), new(2, 10, 5), Orange);
            }
            Part(door, new(-6, 0, 20), new(2, 240, 22), Ink);
            Part(door, new(-6.2, 0, 152), new(2, 4, 195), Ink);
            foreach (int s in Signs)
                Part(door, new(-6.5, s * 12, 132), new(1, 9, 40), Dark);
        }

        string indicator = $"PowerShift.Indicator.{index}";
        Part(door, new(-6.4, 0, 6), new(1, span - 8, 4), Idle, tag: indicator);

        // The sign stays on the lintel when the door rises.
        int sign = Pivot(position - rotation.Vector() * 16 + new FVector(0, 0, 303), rotation);
        foreach (int s in Signs)
            Part(sign, new(0, s * 72, 0), new(2, 56, 4), Idle, tag: indicator);
        if (index == 0)
        {
            foreach (int z in Signs)
                foreach (int s in Signs)
                    Part(sign, new(0, 10 * s, 9 * z), new(3, 25, 6), White, glow: 1,
                        rotation: new(0, 0, 35 * s), tag: indicator);
        }
        else if (index == 2)
        {
            foreach (int s in Signs)
            {
                Part(sign, new(0, 16 * s, 0), new(2, 5, 37), Idle, tag: indicator);
                Part(sign, new(0, 0, 16 * s), new(2, 32, 5), Idle, tag: indicator);
            }
        }
        else
        {
            Disc(sign, 0, 38, 2, Orange, 1, indicator);
            Disc(sign, -2, 23, 2, Ink);
        }
    }

    private void BuildSwitch(int index, FVector position)
    {
        bool locker = index == 1;
        int post = Pivot(position, new(0, locker ? 90 : 0, 0));
        if (!locker)
        {
            Part(post, new(10, 0, -112), new(57, 74, 7), Ink, solid: true);
            Part(post, new(12, 0, -68), new(28, 38, 90), Dark, solid: true);
            Part(post, new(-3, 0, -69), new(3, 10, 70), Orange);
            Part(post, new(12, 0, -20), new(40, 54, 12), Steel);
        }
        Part(post, new(8, 0, 0), new(18, 54, 55), White, solid: true);
        Part(post, new(-2, 0, 0), new(4, 47, 47), Ink);
        Disc(post, -6, 39, 5, Steel);

        int cap = Pivot(new(-10, 0, 0), tag: $"PowerShift.Cap.{index}", parent: post);
        Disc(cap, 0, 32, 7, Orange, .55f, $"PowerShift.Bulb.{index}");
        Disc(cap, -4, 18, 2, White, .8f);
        Disc(cap, -5, 12, 2, Ink);
        Devices.Add(new(PartKind.Button, post, new(-9, 0, 0), default, new(8, 25, 25),
            default, false, false, locker ? "PowerShift.Locker" : "PowerShift.Circuit"));
    }

    private void Cable(int circuit, ReadOnlySpan<FVector> path)
    {
        int segment = 0;
        for (int i = 1; i < path.Length; ++i)
        {
            FVector start = path[i - 1], end = path[i];
            FVector size = Abs(end - start);
            int count = Math.Max(1, (int)Math.Round(size.Size() / 37, MidpointRounding.AwayFromZero));
            // Each straight run shares the Ink tray batch. The lights are addressed
            // individually, in wiring order, including across right-angle turns.
            FVector thickness = new(size.X == 0 ? 10 : 0, size.Y == 0 ? 10 : 0, .6f);
            Box((start + end) * .5, size + thickness, Ink, device: true);
            FVector lamp = size * (.86 / count) +
                new FVector(thickness.X * .65f, thickness.Y * .65f, thickness.Z * 1.6);
            for (int k = 0; k < count; ++k)
            {
                FVector position = start + (end - start) * ((k + .5) / count);
                Part(-1, position, lamp, Idle, tag: $"PowerShift.Cable.{circuit}.{segment++}");
            }
        }
    }

    private void BuildPad()
    {
        int pad = Pivot(new(3200, 0, 3.8), tag: "PowerShift.Pad");
        Part(pad, new(0, 0, -2), new(200, 300, 4), Ink);
        Part(pad, default, new(184, 285, 1), Steel);
        foreach (int s in Signs)
        {
            Part(pad, new(s * 96, 0, .4), new(5, 289, .7), Idle, tag: "PowerShift.Indicator.2");
            Part(pad, new(0, 146 * s, .4), new(195, 5, .7), Idle, tag: "PowerShift.Indicator.2");
            foreach (int k in Signs)
            {
                Part(pad, new(s * 45, k * 34, .9), new(5, 27, .5), Orange, tag: "PowerShift.Corner");
                Part(pad, new(s * 34, k * 45, .9), new(27, 5, .5), Orange, tag: "PowerShift.Corner");
            }
            for (int k = -2; k <= 2; ++k)
                Part(pad, new(k * 14, s * 113, 1), new(8, 27, .6), White, rotation: new(0, 23, 0));
        }
    }

    private void BuildCrate()
    {
        int cube = Part(-1, new(3750, 450, 41), new(80, 80, 80), Orange, solid: true, tag: "PowerShift.Crate");
        for (int axis = 0; axis < 3; ++axis)
        {
            // Each face uses the crate's local space and inherits its 0.8 scale.
            FVector Orient(double depth, double x, double y) => axis switch
            {
                0 => new(depth, x, y),
                1 => new(y, depth, x),
                _ => new(x, y, depth)
            };

            foreach (int face in Signs)
            {
                void Decor(double x, double y, double depth, double width, double height,
                    FLinearColor color, float glow = 0) =>
                    Part(cube, Orient(face * depth, x, y), Orient(1.4, width, height), color, glow: glow);

                Decor(0, 0, 50, 80, 80, Ink);
                Decor(0, 0, 51, 67, 67, Steel);
                foreach (int s in Signs)
                {
                    Decor(s * 29, 0, 52, 4, 65, White);
                    Decor(0, s * 29, 52, 65, 4, White);
                }
                Decor(0, 0, 52, 42, 10, Orange, .75f);
                Decor(0, 0, 52, 10, 42, Orange, .75f);
                foreach (int s in Signs)
                    foreach (int k in Signs)
                        Decor(s * 43, k * 43, 51, 14, 14, Dark);
            }
        }
    }
}
