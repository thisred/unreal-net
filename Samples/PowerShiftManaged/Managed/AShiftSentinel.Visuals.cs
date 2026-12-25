using Orbit.Bindings;

namespace PowerShiftManaged;

public sealed partial class AShiftSentinel
{
    private const double HoverHeight = 66;
    private UStaticMeshComponent? _beam;
    private UPointLightComponent? _light;
    private UMaterialInstanceDynamic? _optic, _beamSkin;
    private float _charge, _kick, _blast;
    private bool _beamShown;

    internal FVector AimPoint => GetActorLocation() + new FVector(0, 0, HoverHeight + 4 * Math.Sin(Scanner?.Phase ?? 0));

    internal void ResetWindup()
    {
        _interval = 2.5f;
        _charge = _blast = _kick = 0;
    }

    internal void FocusScan(float fraction) => _charge = Math.Clamp(fraction, 0, 1);
    internal void PulseFlash() => _blast = .16f;
    internal void Flinch() => _kick = .18f;

    private void SetupOptics()
    {
        var mesh = GetMesh();
        int lens = mesh.GetMaterialIndex("Lens");
        if (lens < 0) throw new InvalidOperationException("The Sentinel skin requires a Lens slot.");
        _optic = mesh.GetMaterial(lens) as UMaterialInstanceDynamic ??
            mesh.CreateDynamicMaterialInstance(lens, mesh.GetMaterial(lens), "");
        _beam = FindComponentByTag<UStaticMeshComponent>("SentinelBeam") ?? AddComponent<UStaticMeshComponent>();
        _beam.AddComponentTag("SentinelBeam");
        _beam.SetVisibility(false);
        _beam.SetCanEverAffectNavigation(false);
        _beam.SetCollisionEnabled(ECollisionEnabled.NoCollision);
        _beam.SetCastShadow(false);
        _beam.SetStaticMesh(World.Load<UStaticMesh>("/Engine/BasicShapes/Cylinder"));
        _beamSkin = _beam.GetMaterial(0) as UMaterialInstanceDynamic ??
            _beam.CreateDynamicMaterialInstance(0, World.Load<UMaterialInterface>("/Game/PowerShift/M_Facility"), "");
        _beamSkin?.SetVectorParameterValue("Tint", new FLinearColor(1, .028f, .01f));
        _light = FindComponentByTag<UPointLightComponent>("SentinelOptic") ?? AddComponent<UPointLightComponent>();
        _light.AddComponentTag("SentinelOptic");
        _light.SetCastShadows(false);
        _light.SetUseInverseSquaredFalloff(false);
        _light.SetLightFalloffExponent(3);
        _light.SetAttenuationRadius(180);
        _light.SetLightColor(new FLinearColor(1, .058f, .018f), false);
    }

    private void UpdateDrone(float dt)
    {
        if (!World.TryGetPlayerViewPoint(out var eye, out _)) return;
        if (_beam == null) SetupOptics();
        _kick = Math.Max(0, _kick - dt);
        _blast = Math.Max(0, _blast - dt);
        float flash = _blast / .16f, recoil = _kick / .18f;
        var center = AimPoint;
        var ray = eye - center;
        var yaw = Math.Atan2(ray.Y, ray.X) * 180 / Math.PI;
        var pitch = Math.Atan2(ray.Z, Math.Sqrt(ray.X * ray.X + ray.Y * ray.Y)) * 180 / Math.PI;
        var rotation = new FRotator(pitch + recoil * 10, yaw, Math.Sin((Scanner?.Phase ?? 0) * .5f) * 4 - recoil * 12);
        var forward = rotation.Vector();
        center -= forward * (recoil * 12 + flash * 6);
        GetMesh().SetWorldLocationAndRotation(center, rotation);
        var lens = center + forward * 31;
        float intensity = 2 + 15 * _charge * _charge + 18 * flash;
        _optic?.SetVectorParameterValue("Emission", recoil > .12f
            ? new FLinearColor(12, 12, 12) : new FLinearColor(intensity, .07f + flash * 2, .01f));
        _light!.SetWorldLocation(lens + forward * 5);
        _light.SetIntensity(.7f + intensity * .32f);
        bool show = _charge > 0 || flash > 0;
        if (_beamShown != show)
        {
            _beam!.SetVisibility(show);
            _beamShown = show;
        }
        if (!show) return;
        // Aim below the camera so the line is visible in first person.
        var segment = eye - new FVector(0, 0, 45) - lens;
        double width = .007 + _charge * .011 + flash * .085;
        _beam!.SetWorldScale3D(new FVector(width, width, segment.Size() * .01));
        double angle = Math.Atan2(segment.Z, Math.Sqrt(segment.X * segment.X + segment.Y * segment.Y));
        _beam.SetWorldLocationAndRotation(lens + segment * .5, new FRotator(angle * 180 / Math.PI - 90, yaw, 0));
        _beamSkin?.SetVectorParameterValue("Emission", new FLinearColor(intensity, .035f + flash * 4, .01f + flash));
    }
}
