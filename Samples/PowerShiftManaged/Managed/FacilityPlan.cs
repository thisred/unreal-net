using Orbit.Bindings;

namespace PowerShiftManaged;

// Pure geometry shared by the game and the editor preview exporter. No world or asset references.
internal sealed partial class FacilityLayout
{
    internal readonly record struct Finish(FLinearColor Color, float Glow);
    internal readonly record struct Batch(bool Solid, Finish Material, bool Device);
    internal readonly Dictionary<Batch, List<FTransform>> Meshes = [];
    internal readonly List<(FVector Position, float Yaw, string Text, float Height, FLinearColor Color)> Labels = [];
    internal readonly List<(FVector Position, FLinearColor Color, float Intensity, float Radius, bool Shadows)> Lights = [];

    internal int ArchitectureBatches { get; }

    internal FacilityLayout()
    {
        Build();
        ArchitectureBatches = Meshes.Count;
        BuildDevices();
    }

    private void Box(FVector position, FVector size, FLinearColor color, bool solid = false,
        float glow = 0, FRotator rotation = default, bool device = false)
    {
        var batch = new Batch(solid, new(color, glow), device);
        if (!Meshes.TryGetValue(batch, out var transforms))
            Meshes.Add(batch, transforms = []);
        transforms.Add(new FTransform(position, rotation.Quaternion(), size * .01));
    }

    private void Label(FVector p, float yaw, string text, float height, FLinearColor color) =>
        Labels.Add((p, yaw, text, height, color));

    // Only key lights cast shadows on the moving devices.
    private void Light(FVector p, FLinearColor color, float intensity, float radius) =>
        Lights.Add((p, color, intensity, radius, p.X is 1880 or 3200 or 3750 or 470));
}
