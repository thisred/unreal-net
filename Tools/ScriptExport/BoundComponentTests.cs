#if !ORBIT_STANDALONE
using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.ScriptExport;

internal static partial class SurfaceTests
{
    private static void VerifyBoundComponents()
    {
        Type[] types = [typeof(ABoundVehicle), typeof(ABoundVehicleChild)];
        VerifyNativeReferences(types);
        string header = Program.Generate(types, report: false);
        var surface = new ScriptSurface(types[1]);
        if (!header.Contains("OrbitBoundComponents=\"Camera:/Script/Engine.CameraComponent|?Hitch:/Script/Engine.PhysicsHandleComponent\"") ||
            header.Contains("CreateDefaultSubobject") || header.Contains("TObjectPtr<UCameraComponent>") ||
            surface.Components.Count != 0 || surface.Properties.Count != 0 || surface.BoundComponents.Count != 2)
            throw new InvalidDataException("Component requirements must be inherited without creating component, field or slot aliases.");
        Reject("Use [BindComponent] alone", typeof(UBoundOnObject));
        Reject("Use [BindComponent] alone", typeof(ABoundMixed));
        Reject("Unsupported [BindComponent]", typeof(ABoundNonComponent));
        Reject("public get-only partial [BindComponent]", typeof(ABoundNotGenerated));
        Reject("Optional = true", typeof(ABoundNotNullable));
        Reject("duplicate [BindComponent]", typeof(ABoundVehicle), typeof(ABoundVehicleDuplicate));
        Reject("Invalid or duplicate [BindComponent]", typeof(ABoundBadName));
        Console.WriteLine("PASS  inherited named components, optional handles, type, metadata and name validation.");
    }
}

[UClass, ActorDefaults(BlueprintRoot = true)]
public class ABoundVehicle : APawn
{
    [GeneratedBinding, BindComponent(Name = "Camera")] public UCameraComponent Lens => null!;
}
[UClass] public sealed class ABoundVehicleChild : ABoundVehicle
{
    [GeneratedBinding, BindComponent(Optional = true)] public UPhysicsHandleComponent? Hitch => null;
}
[UClass] public sealed class ABoundVehicleDuplicate : ABoundVehicle
{
    [GeneratedBinding, BindComponent(Name = "camera")] public UCameraComponent Other => null!;
}
[UClass] public sealed class UBoundOnObject : UObject
{
    [GeneratedBinding, BindComponent] public UCameraComponent Lens => null!;
}
[UClass] public sealed class ABoundMixed : AActor
{
    [GeneratedBinding, BindComponent, DefaultComponent] public UCameraComponent Lens => null!;
}
[UClass] public sealed class ABoundNonComponent : AActor
{
    [GeneratedBinding, BindComponent] public string Lens => "";
}
[UClass] public sealed class ABoundNotGenerated : AActor
{
    [BindComponent] public UCameraComponent Lens => null!;
}
[UClass] public sealed class ABoundNotNullable : AActor
{
    [GeneratedBinding, BindComponent(Optional = true)] public UCameraComponent Lens => null!;
}
[UClass] public sealed class ABoundBadName : AActor
{
    [GeneratedBinding, BindComponent(Name = "Lens|Bad")] public UCameraComponent Lens => null!;
}
#endif
