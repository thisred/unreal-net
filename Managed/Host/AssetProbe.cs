using Orbit.Bindings;
using static Orbit.Host.ActorProbe;

namespace Orbit.Host;

internal static class AssetProbe
{
    private const string Folder = "/Game/Orbit/Signals/";
    private const string Mesh = "/Engine/BasicShapes/Cube";

    internal static void VerifyNativeMesh(string evidence, ActorWorld world, UStaticMeshComponent component)
    {
        var cube = world.Load<UStaticMesh>(Mesh);
        var surface = world.Load<UMaterial>(Folder + "M_Signal");
        var grid = world.Load<UTexture2D>(Folder + "T_SignalA");
        var stripes = world.Load<UTexture2D>(Folder + "T_SignalB");
        if (!ReferenceEquals(cube, world.Load<UStaticMesh>(Mesh + ".Cube")) ||
            !ReferenceEquals(surface, world.LoadMaterial(Folder + "M_Signal.M_Signal")) ||
            !ReferenceEquals(grid, world.Load<UTexture>(Folder + "T_SignalA.T_SignalA")) ||
            !ReferenceEquals(stripes, world.Load<UTexture>(Folder + "T_SignalB")) ||
            ReferenceEquals(grid, stripes))
        {
            throw new InvalidOperationException("The asset class or path changed the identity of a loaded object.");
        }

        Expect<ArgumentException>(() => world.Load<UTexture>("T_SignalA"));
        Expect<ArgumentException>(() => world.Load<UTexture>(Folder + "T_SignalA.Other"));
        Expect<ArgumentException>(() => world.Load<UStaticMesh>(Mesh + "\0"));
        Expect<TypeLoadException>(() => world.Load<UTexture2D>(Folder + "MissingSignal"));
        Expect<TypeLoadException>(() => world.Load<UStaticMesh>(Folder + "T_SignalA"));
        Expect<TypeLoadException>(() => world.Load<UMaterial>(Mesh));
        Expect<NotSupportedException>(() => world.Load<ULevel>(Mesh));

        if (component.GetStaticMesh() != null || !component.SetStaticMesh(cube) ||
            !ReferenceEquals(component.GetStaticMesh(), cube))
        {
            throw new InvalidOperationException("Could not install a static mesh on the native target point.");
        }
        component.SetMaterial(0, surface);
        if (!ReferenceEquals(component.GetMaterial(0), surface))
        {
            throw new InvalidOperationException("The mesh did not retain its material.");
        }
        var dynamic = component.CreateDynamicMaterialInstance(0, surface, "")
            ?? throw new InvalidOperationException("Could not instance the scan material.");
        if (!ReferenceEquals(dynamic.GetTextureParameterValue("Pattern"), grid))
        {
            throw new InvalidOperationException("The scan material did not resolve its default texture.");
        }
        dynamic.SetTextureParameterValue("Pattern", stripes);
        if (!ReferenceEquals(dynamic.GetTextureParameterValue("Pattern"), stripes))
        {
            throw new InvalidOperationException("The scan material did not switch textures.");
        }
        dynamic.SetTextureParameterValue("Pattern", grid);
        if (!ReferenceEquals(dynamic.GetTextureParameterValue("Pattern"), grid) || !component.SetStaticMesh(null) ||
            component.GetStaticMesh() != null)
        {
            throw new InvalidOperationException("Could not restore the texture or remove the mesh.");
        }
        File.WriteAllLines(Path.Combine(evidence, "asset-loads.txt"),
            [cube.GetName(), surface.GetName(), grid.GetName(), stripes.GetName(), "restored", "cleared"]);
    }

    internal static void VerifySwap(ActorWorld world, UStaticMeshComponent component, int version)
    {
        var model = world.Load<UStaticMesh>(version == 1 ? "/Engine/BasicShapes/Sphere" : Mesh);
        if (!ReferenceEquals(model, component.GetStaticMesh()))
        {
            throw new InvalidOperationException("The active model did not follow the patch.");
        }
        if (version == 2 && (component.GetMaterial(0) is not UMaterialInstanceDynamic dynamic ||
            !ReferenceEquals(dynamic.GetTextureParameterValue("Pattern"), world.Load<UTexture2D>(Folder + "T_SignalB"))))
        {
            throw new InvalidOperationException("The active material did not retain the patch texture.");
        }
    }
}
