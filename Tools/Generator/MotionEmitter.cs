using Conversion = Orbit.Generator.ActorEmitter.Conversion;

namespace Orbit.Generator;

internal static class MotionEmitter
{
    internal static string MakeTransform(string data) =>
        $"FTransform(FQuat({data}[3], {data}[4], {data}[5], {data}[6]), " +
        $"FVector({data}[0], {data}[1], {data}[2]), FVector({data}[7], {data}[8], {data}[9]))";

    internal static string ReadTransform(string call, string destination = "Out")
    {
        // UE may use SIMD padding. Marshal translation, XYZW quaternion and scale as ten doubles.
        return $"const FTransform& Transform = {call};\n" +
            "    const FVector T = Transform.GetTranslation();\n" +
            "    const FQuat Q = Transform.GetRotation();\n" +
            "    const FVector S = Transform.GetScale3D();\n" +
            $"    {destination}[0] = T.X; {destination}[1] = T.Y; {destination}[2] = T.Z;\n" +
            $"    {destination}[3] = Q.X; {destination}[4] = Q.Y; {destination}[5] = Q.Z; {destination}[6] = Q.W;\n" +
            $"    {destination}[7] = S.X; {destination}[8] = S.Y; {destination}[9] = S.Z;";
    }

    internal static Conversion? TryConvert(Method method, int slot)
    {
        if (method.Owner is not ("AActor" or "USceneComponent"))
        {
            return null;
        }
        string key = method.Owner == "AActor" ? "Id.Key" : "_key";
        string name = method.Name;
        string managed = name.StartsWith("K2_", StringComparison.Ordinal) ? name[3..] : name;
        if (method.Result == "FTransform" && method.Args.Length == 0)
        {
            return new("double* Out", ReadTransform($"Target->{name}()"),
                $"FTransform {managed}()", $"return _world.ReadValue<FTransform>({slot}, {key});");
        }
        if (method.Owner == "AActor")
        {
            if (name == "GetActorBounds" && method.Result == "void" &&
                method.Args is ["bool", "out FVector&", "out FVector&", "bool"])
            {
                return Bounds(slot);
            }
            if (name == "GetActorEyesViewPoint" && method.Result == "void" &&
                method.Args is ["out FVector&", "out FRotator&"])
            {
                return Eyes(slot);
            }
            if (name == "K2_TeleportTo" && method.Result == "bool" && method.Args is ["FVector", "FRotator"])
            {
                return Move(method, slot, key, managed, paired: true, hasSweepParameters: false);
            }
        }
        if (method.Result is not ("bool" or "void") ||
            !(name.StartsWith("K2_Add", StringComparison.Ordinal) || name.StartsWith("K2_Set", StringComparison.Ordinal)))
        {
            return null;
        }
        return method.Args switch
        {
            ["FVector" or "FRotator" or "FTransform const&", "bool", "out FHitResult&", "bool"] =>
                Move(method, slot, key, managed, paired: false, hasSweepParameters: true),
            ["FVector", "FRotator", "bool", "out FHitResult&", "bool"] =>
                Move(method, slot, key, managed, paired: true, hasSweepParameters: true),
            _ => null
        };
    }

    private static Conversion Move(Method method, int slot, string key, string managed, bool paired, bool hasSweepParameters)
    {
        string type = method.Args[0] == "FTransform const&" ? "FTransform" : method.Args[0];
        var (nativeParameters, nativeValues) = type switch
        {
            "FVector" when paired => ("const FOrbitVector* Location, const double* Rotation",
                "ToVector(*Location), FRotator(Rotation[0], Rotation[1], Rotation[2])"),
            "FVector" => ("const FOrbitVector* Value", "ToVector(*Value)"),
            "FRotator" => ("const double* Value", "FRotator(Value[0], Value[1], Value[2])"),
            "FTransform" => ("const double* Value", MakeTransform("Value")),
            _ => throw new InvalidDataException(type)
        };
        // Preserve names for existing named arguments on the original two movement APIs.
        string arg = managed is "SetActorLocation" or "SetRelativeLocation" ? "position" : "value";
        string parameters = paired ? "FVector location, FRotator rotation" : $"{type} {arg}";
        string inputs = paired ? "FVector*, FRotator*" : $"{type}*";
        string addresses = paired ? "&location, &rotation" : $"&{arg}";
        string validate = paired ? "location.Validate();\n        rotation.Validate();" : $"{arg}.Validate();";
        if (hasSweepParameters)
        {
            nativeParameters += ", uint8 Teleport, FOrbitHit* SweepHit";
            nativeValues += ", SweepHit != nullptr, Hit, Teleport != 0";
            inputs += ", byte, NativeHit*";
            addresses += ", teleport ? (byte)1 : (byte)0";
        }
        bool returnsBool = method.Result == "bool";
        string native = hasSweepParameters ? "FHitResult Hit;\n    " : "";
        string invoke = $"Target->{method.Name}({nativeValues})";
        native += returnsBool ? $"*Out = {invoke} ? 1 : 0;" : $"{invoke};";
        if (hasSweepParameters)
            native += "\n    if (SweepHit) return CopyHit(Hit, SweepHit);";
        if (returnsBool)
        {
            nativeParameters += ", uint8* Out";
            inputs += ", byte*";
        }

        string Body(bool sweep)
        {
            string args = addresses;
            string body = validate + $"\n        var call = (delegate* unmanaged[Cdecl]<ulong, {inputs}, int>)_world.Function({slot});";
            if (hasSweepParameters) args += sweep ? ", &nativeHit" : ", null";
            if (sweep) body += "\n        NativeHit nativeHit;";
            if (returnsBool)
            {
                body += "\n        byte moved;";
                args += ", &moved";
            }
            body += $"\n        Check(call({key}, {args}));";
            if (sweep) body += "\n        hit = _world.DecodeHit(nativeHit);";
            if (returnsBool) body += "\n        return moved != 0;";
            return body;
        }

        string signature = $"{method.Result} {managed}({parameters}";
        return hasSweepParameters
            ? new(nativeParameters, native, signature + ", bool teleport = false)", Body(false),
                signature + ", out FHitResult hit, bool teleport = false)", Body(true))
            : new(nativeParameters, native, signature + ")", Body(false));
    }

    private static Conversion Bounds(int slot)
    {
        return new("uint8 Colliding, FOrbitVector* Origin, FOrbitVector* Extent, uint8 IncludeChildren",
            "FVector Center, HalfSize;\n" +
            "    Target->GetActorBounds(Colliding != 0, Center, HalfSize, IncludeChildren != 0);\n" +
            "    *Origin = FromVector(Center);\n    *Extent = FromVector(HalfSize);",
            "void GetActorBounds(bool onlyCollidingComponents, out FVector origin, out FVector boxExtent, bool includeFromChildActors = false)",
            $"var call = (delegate* unmanaged[Cdecl]<ulong, byte, FVector*, FVector*, byte, int>)_world.Function({slot});\n" +
            "        FVector center, halfSize;\n" +
            "        Check(call(Id.Key, onlyCollidingComponents ? (byte)1 : (byte)0, &center, &halfSize, includeFromChildActors ? (byte)1 : (byte)0));\n" +
            "        origin = center;\n        boxExtent = halfSize;");
    }

    private static Conversion Eyes(int slot)
    {
        return new("FOrbitVector* Location, double* Rotation",
            "FVector Position;\n    FRotator View;\n" +
            "    Target->GetActorEyesViewPoint(Position, View);\n    *Location = FromVector(Position);\n" +
            "    Rotation[0] = View.Pitch; Rotation[1] = View.Yaw; Rotation[2] = View.Roll;",
            "void GetActorEyesViewPoint(out FVector location, out FRotator rotation)",
            $"var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, FRotator*, int>)_world.Function({slot});\n" +
            "        FVector position;\n        FRotator view;\n        Check(call(Id.Key, &position, &view));\n" +
            "        location = position;\n        rotation = view;");
    }
}
