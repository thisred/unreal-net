using System.Runtime.InteropServices;
using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

public sealed partial class APowerRules
{
    // Called by the lab once the rule actor is bound, before the first physics step.
    // The lab owns the components. A script swap leaves them and their materials intact.
    [UFunction]
    public int BuildArchitecture(float lightScale)
    {
        const string tag = "PowerShift.Architecture";
        var lab = World.FindActorByTag("PowerShift.Lab");
        if (lab == null) return 0;
        var existing = lab.GetComponentsByTag<UInstancedStaticMeshComponent>(tag);
        if (existing.Length != 0) return existing.Length;

        var layout = new FacilityLayout();
        var box = World.Load<UStaticMesh>("/Engine/BasicShapes/Cube");
        var cylinder = World.Load<UStaticMesh>("/Engine/BasicShapes/Cylinder");
        var surface = World.Load<UMaterialInterface>("/Game/PowerShift/M_Facility");
        var palette = new Dictionary<FacilityLayout.Finish, UMaterialInstanceDynamic>();
        var created = new List<USceneComponent>();

        T Add<T>(bool architecture = true, string? stableName = null) where T : USceneComponent
        {
            var component = stableName == null ? lab.AddComponent<T>() : lab.AddComponent<T>(stableName);
            created.Add(component);
            component.AddComponentTag("FacilityPart");
            if (architecture) component.AddComponentTag(tag);
            component.SetCanEverAffectNavigation(false);
            return component;
        }

        void Mesh(UStaticMeshComponent mesh, UStaticMesh asset, FacilityLayout.Finish finish, bool solid,
            bool moving = false, bool hidden = false)
        {
            if (!mesh.SetStaticMesh(asset)) throw new InvalidOperationException("Cannot set facility mesh.");
            if (palette.TryGetValue(finish, out var material)) mesh.SetMaterial(0, material);
            else palette.Add(finish, ApplyFinish(mesh, surface, finish));
            if (solid) mesh.SetCollisionProfileName(moving ? "BlockAllDynamic" : "BlockAll", false);
            if (hidden) mesh.SetVisibility(false);
            mesh.SetCastShadow(solid && !hidden);
        }

        try
        {
            foreach (var (batch, transforms) in layout.Meshes)
            {
                // Character movement replicates references to the floor under each player.
                static string Bits(float value) => BitConverter.SingleToUInt32Bits(value).ToString("X8");
                var (color, glow) = batch.Material;
                var mesh = Add<UInstancedStaticMeshComponent>(!batch.Device, batch.Solid
                    ? $"Facility_{Bits(color.R)}{Bits(color.G)}{Bits(color.B)}{Bits(color.A)}{Bits(glow)}_{batch.Device}" : null);
                Mesh(mesh, box, batch.Material, batch.Solid);
                mesh.AddInstances(CollectionsMarshal.AsSpan(transforms), shouldReturnIndices: false, updateNavigation: false);
                if (mesh.GetInstanceCount() != transforms.Count)
                    throw new InvalidOperationException("Incomplete facility mesh batch.");
            }

            foreach (var label in layout.Labels)
            {
                var text = Add<UTextRenderComponent>();
                text.SetRelativeLocation(label.Position);
                text.SetRelativeRotation(new FRotator(0, label.Yaw, 0));
                text.SetText(label.Text);
                text.SetHorizontalAlignment(EHorizTextAligment.EHTA_Center);
                text.SetVerticalAlignment(EVerticalTextAligment.EVRTA_TextCenter);
                text.SetWorldSize(label.Height);
                text.SetTextRenderColor(label.Color.ToFColor(true));
                text.SetCastShadow(false);
            }

            foreach (var lamp in layout.Lights)
            {
                var light = Add<UPointLightComponent>();
                light.SetRelativeLocation(lamp.Position);
                light.SetUseInverseSquaredFalloff(false);
                light.SetLightFalloffExponent(5);
                light.SetLightColor(lamp.Color, true);
                light.SetAttenuationRadius(lamp.Radius);
                light.SetIntensity(lamp.Intensity * lightScale);
                light.SetCastShadows(lamp.Shadows);
            }

            int first = created.Count;
            UStaticMeshComponent? crate = null;
            foreach (var d in layout.Devices)
            {
                USceneComponent node = d.Kind switch
                {
                    FacilityLayout.PartKind.Pivot => Add<USceneComponent>(false),
                    FacilityLayout.PartKind.Button => Add<UBoxComponent>(false),
                    _ => Add<UStaticMeshComponent>(false)
                };
                if (d.Parent >= 0 && !node.AttachTo(created[first + d.Parent]))
                    throw new InvalidOperationException($"Cannot attach device {d.Tag}.");
                if (d.Tag.Length > 0) node.AddComponentTag(d.Tag);
                node.SetRelativeLocationAndRotation(d.Position, d.Rotation);
                if (node is UStaticMeshComponent part)
                {
                    part.SetRelativeScale3D(d.Size * .01);
                    Mesh(part, d.Kind == FacilityLayout.PartKind.Cylinder ? cylinder : box,
                        d.Material, d.Solid, moving: true, hidden: d.Hidden);
                    if (d.Tag == "PowerShift.Crate") crate = part;
                }
                else if (node is UBoxComponent button)
                {
                    button.SetBoxExtent(d.Size, false);
                    button.SetCollisionResponseToAllChannels(ECollisionResponse.ECR_Ignore);
                    button.SetCollisionResponseToChannel(ECollisionChannel.ECC_Visibility, ECollisionResponse.ECR_Block);
                    button.SetCollisionEnabled(ECollisionEnabled.QueryOnly);
                }
            }
            if (crate == null) throw new InvalidOperationException("Missing crate.");
            // Activate only after the floor and all attached decoration are in place.
            crate.SetCollisionProfileName("PhysicsActor", false);
            crate.SetCollisionResponseToChannel(ECollisionChannel.ECC_Visibility, ECollisionResponse.ECR_Block);
            crate.SetCollisionResponseToChannel(ECollisionChannel.ECC_Pawn, ECollisionResponse.ECR_Block);
            crate.SetLinearDamping(.8f);
            crate.SetAngularDamping(4);
            crate.SetPhysicsAxisLocks(PhysicsAxes.None, PhysicsAxes.All);
            crate.SetSimulatePhysics(true);
            crate.SetMassOverrideInKg("", 12, true);
            crate.SetUseCCD(true, "");
            _crate = crate;
            return layout.ArchitectureBatches;
        }
        catch
        {
            for (int i = created.Count - 1; i >= 0; --i)
                if (created[i].IsValid()) created[i].DestroyComponent();
            throw;
        }
    }

    internal static UMaterialInstanceDynamic ApplyFinish(UStaticMeshComponent mesh, UMaterialInterface surface,
        FacilityLayout.Finish finish)
    {
        var material = mesh.CreateDynamicMaterialInstance(0, surface, "")
            ?? throw new InvalidOperationException("Cannot create facility material.");
        SetFinish(material, finish);
        material.SetScalarParameterValue("Roughness", .56f);
        return material;
    }

    internal static void SetFinish(UMaterialInstanceDynamic material, FacilityLayout.Finish finish)
    {
        var (color, glow) = finish;
        float power = .31f + glow;
        material.SetVectorParameterValue("Tint", color);
        material.SetVectorParameterValue("Emission",
            new FLinearColor(color.R * power, color.G * power, color.B * power, color.A * power));
    }
}
