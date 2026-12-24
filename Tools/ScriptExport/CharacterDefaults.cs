using System.Globalization;
using System.Reflection;
using System.Text;
using Orbit.Bindings;
using Orbit.Contracts;
using Camera = Orbit.Bindings.CameraDefaultsAttribute;
using Character = Orbit.Bindings.CharacterDefaultsAttribute;

namespace Orbit.ScriptExport;

internal static class CharacterDefaultsEmitter
{
    // Read named arguments so an explicit false or zero is distinct from an omitted setting.
    // Emit in a fixed order so reordering the arguments never changes the static editor schema.
    internal static string Generate(Type type, ScriptSurface surface, HashSet<string> headers)
    {
        var code = new StringBuilder();
        if (type.CustomAttributes.FirstOrDefault(a => a.AttributeType == typeof(Character)) is { } character)
        {
            if (surface.ActorBase != ScriptActorBase.Character)
                throw new InvalidDataException($"[CharacterDefaults] requires a [UClass] ACharacter on {type.FullName}.");
            headers.Add("Components/CapsuleComponent.h");
            headers.Add("GameFramework/CharacterMovementComponent.h");
            EmitCharacter(code, new Settings(type.Name, character), surface.ManagedBase);
        }
        const BindingFlags flags = BindingFlags.DeclaredOnly | BindingFlags.Public | BindingFlags.NonPublic |
            BindingFlags.Instance | BindingFlags.Static;
        foreach (var property in type.GetProperties(flags).OrderBy(p => p.Name, StringComparer.Ordinal))
        {
            if (property.CustomAttributes.FirstOrDefault(a => a.AttributeType == typeof(Camera)) is not { } camera) continue;
            if (!surface.Components.Any(c => c.Property == property && c.NativeType == "UCameraComponent"))
                throw new InvalidDataException($"[CameraDefaults] requires a [DefaultComponent] UCameraComponent on {type.Name}.{property.Name}.");
            headers.Add("Engine/Scene.h");
            EmitCamera(code, property.Name, new Settings($"{type.Name}.{property.Name}", camera));
        }
        return code.ToString();
    }

    private static void EmitCharacter(StringBuilder code, Settings s, Type? parent)
    {
        const string capsule = "this->GetCapsuleComponent()->";
        const string movement = "this->GetCharacterMovement()->";
        const string nav = movement + "GetNavAgentPropertiesRef().";
        var radius = s.Float(nameof(Character.CapsuleRadius), float.Epsilon);
        var half = s.Float(nameof(Character.CapsuleHalfHeight), float.Epsilon);
        if (radius != null || half != null)
        {
            var effectiveRadius = radius;
            var effectiveHalf = half;
            for (; parent != null && (effectiveRadius == null || effectiveHalf == null); parent = parent.BaseType)
            {
                if (parent.CustomAttributes.FirstOrDefault(a => a.AttributeType == typeof(Character)) is not { } inherited)
                    continue;
                var defaults = new Settings(parent.Name, inherited);
                effectiveRadius ??= defaults.Float(nameof(Character.CapsuleRadius), float.Epsilon);
                effectiveHalf ??= defaults.Float(nameof(Character.CapsuleHalfHeight), float.Epsilon);
            }
            if (effectiveRadius > effectiveHalf) throw new InvalidDataException($"CapsuleHalfHeight must be at least CapsuleRadius on {s.Owner}.");
            string r = radius.HasValue ? Literal(radius.Value) : capsule + "GetUnscaledCapsuleRadius()";
            string h = half.HasValue ? Literal(half.Value) : capsule + "GetUnscaledCapsuleHalfHeight()";
            code.AppendLine($"        {capsule}InitCapsuleSize({r}, {h});");
        }
        s.Set(code, nameof(Character.BaseEyeHeight), "this->BaseEyeHeight");
        s.Set(code, nameof(Character.UseControllerRotationYaw), "this->bUseControllerRotationYaw");
        s.Set(code, nameof(Character.UseControllerRotationPitch), "this->bUseControllerRotationPitch");
        s.Set(code, nameof(Character.UseControllerRotationRoll), "this->bUseControllerRotationRoll");
        s.Set(code, nameof(Character.MaxWalkSpeed), movement + "MaxWalkSpeed", 0);
        s.Set(code, nameof(Character.MaxAcceleration), movement + "MaxAcceleration", 0);
        s.Set(code, nameof(Character.BrakingDecelerationWalking), movement + "BrakingDecelerationWalking", 0);
        s.Set(code, nameof(Character.MaxStepHeight), movement + "MaxStepHeight", 0);
        s.Set(code, nameof(Character.CanJump), nav + "bCanJump");
        s.Set(code, nameof(Character.CanCrouch), nav + "bCanCrouch");
        s.Set(code, nameof(Character.OrientRotationToMovement), movement + "bOrientRotationToMovement");
    }

    private static void EmitCamera(StringBuilder code, string member, Settings s)
    {
        string camera = $"this->{member}->";
        string post = camera + "PostProcessSettings.";
        var x = s.Float(nameof(Camera.X));
        var y = s.Float(nameof(Camera.Y));
        var z = s.Float(nameof(Camera.Z));
        if (x != null || y != null || z != null)
            code.AppendLine($"        {camera}SetRelativeLocation(FVector({Literal(x ?? 0)}, {Literal(y ?? 0)}, {Literal(z ?? 0)}));");
        s.Set(code, nameof(Camera.UsePawnControlRotation), camera + "bUsePawnControlRotation");
        if (s.Float(nameof(Camera.FieldOfView), .001f, 360) is { } fov)
            code.AppendLine($"        {camera}SetFieldOfView({Literal(fov)});");
        if (s.Values.TryGetValue(nameof(Camera.ManualExposure), out var manual))
        {
            code.AppendLine($"        {post}bOverride_AutoExposureMethod = {(manual is true ? "true" : "false")};");
            if (manual is true) code.AppendLine($"        {post}AutoExposureMethod = AEM_Manual;");
        }
        Override(nameof(Camera.ApplyPhysicalCameraExposure), "AutoExposureApplyPhysicalCameraExposure");
        Override(nameof(Camera.ExposureBias), "AutoExposureBias");
        Override(nameof(Camera.MotionBlurAmount), "MotionBlurAmount", 0);
        Override(nameof(Camera.BloomIntensity), "BloomIntensity", 0);

        void Override(string key, string field, float min = float.MinValue)
        {
            if (!s.Values.ContainsKey(key)) return;
            code.AppendLine($"        {post}bOverride_{field} = true;");
            s.Set(code, key, post + field, min);
        }
    }

    private static string Literal(float value)
    {
        string literal = value.ToString("R", CultureInfo.InvariantCulture);
        return literal + (literal.Contains('.') || literal.Contains('E') ? "f" : ".0f");
    }

    private sealed class Settings(string owner, CustomAttributeData data)
    {
        internal string Owner { get; } = owner;
        internal Dictionary<string, object?> Values { get; } =
            data.NamedArguments.ToDictionary(a => a.MemberName, a => a.TypedValue.Value, StringComparer.Ordinal);

        internal float? Float(string key, float min = float.MinValue, float max = float.MaxValue)
        {
            if (!Values.TryGetValue(key, out var value)) return null;
            if (value is not float f || !float.IsFinite(f) || f < min || f > max)
                throw new InvalidDataException($"Invalid {key} on {Owner}.");
            return f;
        }

        internal void Set(StringBuilder code, string key, string field, float min = float.MinValue)
        {
            if (!Values.TryGetValue(key, out var value)) return;
            string literal = value is bool flag ? (flag ? "true" : "false") : Literal(Float(key, min)!.Value);
            code.AppendLine($"        {field} = {literal};");
        }
    }
}
