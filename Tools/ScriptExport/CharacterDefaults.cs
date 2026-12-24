using System.Globalization;
using System.Text;
using Orbit.Contracts;
using Camera = Orbit.Bindings.CameraDefaultsAttribute;
using Character = Orbit.Bindings.CharacterDefaultsAttribute;

namespace Orbit.ScriptExport;

internal static class CharacterDefaultsEmitter
{
    // Super has already applied inherited settings. Only add this constructor's
    // assignments, leaving unspecified properties at their native values.
    internal static string Generate(ScriptSurface surface, HashSet<string> headers)
    {
        var code = new StringBuilder();
        if (surface.DeclaredCharacterDefaults is { } character)
        {
            headers.Add("Components/CapsuleComponent.h");
            headers.Add("GameFramework/CharacterMovementComponent.h");
            EmitCharacter(code, character);
        }
        foreach (var component in surface.Components.Skip(surface.InheritedComponentCount).OrderBy(c => c.Name, StringComparer.Ordinal))
        {
            if (component.CameraDefaults is not { } camera) continue;
            headers.Add("Engine/Scene.h");
            EmitCamera(code, component.Name, camera);
        }
        return code.ToString();
    }

    private static void EmitCharacter(StringBuilder code, ScriptOverrides s)
    {
        const string capsule = "this->GetCapsuleComponent()->";
        const string movement = "this->GetCharacterMovement()->";
        const string nav = movement + "GetNavAgentPropertiesRef().";
        var radius = s.Float(nameof(Character.CapsuleRadius));
        var half = s.Float(nameof(Character.CapsuleHalfHeight));
        if (radius != null || half != null)
        {
            string r = radius.HasValue ? Literal(radius.Value) : capsule + "GetUnscaledCapsuleRadius()";
            string h = half.HasValue ? Literal(half.Value) : capsule + "GetUnscaledCapsuleHalfHeight()";
            code.AppendLine($"        {capsule}InitCapsuleSize({r}, {h});");
        }
        s.Set(code, nameof(Character.BaseEyeHeight), "this->BaseEyeHeight");
        s.Set(code, nameof(Character.UseControllerRotationYaw), "this->bUseControllerRotationYaw");
        s.Set(code, nameof(Character.UseControllerRotationPitch), "this->bUseControllerRotationPitch");
        s.Set(code, nameof(Character.UseControllerRotationRoll), "this->bUseControllerRotationRoll");
        s.Set(code, nameof(Character.MaxWalkSpeed), movement + "MaxWalkSpeed");
        s.Set(code, nameof(Character.MaxAcceleration), movement + "MaxAcceleration");
        s.Set(code, nameof(Character.BrakingDecelerationWalking), movement + "BrakingDecelerationWalking");
        s.Set(code, nameof(Character.MaxStepHeight), movement + "MaxStepHeight");
        s.Set(code, nameof(Character.CanJump), nav + "bCanJump");
        s.Set(code, nameof(Character.CanCrouch), nav + "bCanCrouch");
        s.Set(code, nameof(Character.OrientRotationToMovement), movement + "bOrientRotationToMovement");
    }

    private static void EmitCamera(StringBuilder code, string member, ScriptOverrides s)
    {
        string camera = $"this->{member}->";
        string post = camera + "PostProcessSettings.";
        var x = s.Float(nameof(Camera.X));
        var y = s.Float(nameof(Camera.Y));
        var z = s.Float(nameof(Camera.Z));
        if (x != null || y != null || z != null)
            code.AppendLine($"        {camera}SetRelativeLocation(FVector({Literal(x ?? 0)}, {Literal(y ?? 0)}, {Literal(z ?? 0)}));");
        s.Set(code, nameof(Camera.UsePawnControlRotation), camera + "bUsePawnControlRotation");
        if (s.Float(nameof(Camera.FieldOfView)) is { } fov)
            code.AppendLine($"        {camera}SetFieldOfView({Literal(fov)});");
        if (s.Values.TryGetValue(nameof(Camera.ManualExposure), out var manual))
        {
            code.AppendLine($"        {post}bOverride_AutoExposureMethod = {(manual is true ? "true" : "false")};");
            if (manual is true) code.AppendLine($"        {post}AutoExposureMethod = AEM_Manual;");
        }
        Override(nameof(Camera.ApplyPhysicalCameraExposure), "AutoExposureApplyPhysicalCameraExposure");
        Override(nameof(Camera.ExposureBias), "AutoExposureBias");
        Override(nameof(Camera.MotionBlurAmount), "MotionBlurAmount");
        Override(nameof(Camera.BloomIntensity), "BloomIntensity");

        void Override(string key, string field)
        {
            if (!s.Values.ContainsKey(key)) return;
            code.AppendLine($"        {post}bOverride_{field} = true;");
            s.Set(code, key, post + field);
        }
    }

    private static string Literal(float value)
    {
        string literal = value.ToString("R", CultureInfo.InvariantCulture);
        return literal + (literal.Contains('.') || literal.Contains('E') ? "f" : ".0f");
    }

    private static void Set(this ScriptOverrides settings, StringBuilder code, string key, string field)
    {
        if (!settings.Values.TryGetValue(key, out var value)) return;
        string literal = value is bool flag ? (flag ? "true" : "false") : Literal((float)value);
        code.AppendLine($"        {field} = {literal};");
    }
}
