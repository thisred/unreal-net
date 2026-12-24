using Orbit.Bindings;

namespace PowerShiftManaged;

internal sealed partial class FacilityLayout
{
    // The SDK runs this factory when compiling the project, never during PIE or a DLL swap.
    [EditorPreview("Facility")]
    internal static ScenePreview CreatePreview()
    {
        const string cube = "/Engine/BasicShapes/Cube.Cube";
        const string cylinder = "/Engine/BasicShapes/Cylinder.Cylinder";
        const string surface = "/Game/PowerShift/M_Facility.M_Facility";
        var plan = new FacilityLayout();
        var preview = new ScenePreview("FacilityPart");
        var palette = new Dictionary<Finish, int>();

        int Material(Finish finish)
        {
            if (palette.TryGetValue(finish, out int index)) return index;
            var (color, glow) = finish;
            float power = .31f + glow;
            index = preview.AddMaterial(surface, new Dictionary<string, FLinearColor>
            {
                ["Tint"] = color,
                ["Emission"] = new(color.R * power, color.G * power, color.B * power, color.A * power)
            }, new Dictionary<string, float> { ["Roughness"] = .56f });
            palette.Add(finish, index);
            return index;
        }

        foreach (var (batch, instances) in plan.Meshes)
            preview.AddInstances(FTransform.Identity, cube, instances, Material(batch.Material),
                batch.Solid ? "BlockAll" : "NoCollision", castShadow: batch.Solid);

        foreach (var label in plan.Labels)
        {
            var local = new FTransform(label.Position, new FRotator(0, label.Yaw, 0).Quaternion(), new(1, 1, 1));
            preview.AddText(local, label.Text, label.Height, label.Color);
        }

        foreach (var lamp in plan.Lights)
            preview.AddPointLight(FTransform.Identity with { Translation = lamp.Position },
                lamp.Color, lamp.Intensity, lamp.Radius, 5, lamp.Shadows);

        int firstDevice = preview.NodeCount;
        foreach (var device in plan.Devices)
        {
            int parent = device.Parent < 0 ? -1 : firstDevice + device.Parent;
            var local = new FTransform(device.Position, device.Rotation.Quaternion(), new(1, 1, 1));
            switch (device.Kind)
            {
                case PartKind.Pivot:
                    preview.AddPivot(local, parent, device.Tag);
                    break;
                case PartKind.Button:
                    preview.AddBoxCollision(local, device.Size, parent, device.Tag);
                    break;
                case PartKind.Box:
                case PartKind.Cylinder:
                    preview.AddMesh(local with { Scale3D = device.Size * .01 },
                        device.Kind == PartKind.Box ? cube : cylinder, Material(device.Material),
                        device.Solid ? "BlockAllDynamic" : "NoCollision", device.Hidden,
                        device.Solid && !device.Hidden, parent, device.Tag);
                    break;
                default:
                    throw new InvalidDataException($"Unsupported device kind {device.Kind}.");
            }
        }

        return preview;
    }
}
