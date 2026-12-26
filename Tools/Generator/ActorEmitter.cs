using System.Text;

namespace Orbit.Generator;

internal static class ActorEmitter
{
    internal static readonly string[] Adapters =
    [
        "SpawnTargetPoint", "ActorIsValid", "DestroyActor",
        "LoadActorClass", "SpawnActor", "FindSceneComponent", "ComponentIsValid", "GetActorClassPath", "SetScriptSink",
        "ReadScriptValue", "WriteScriptValue", "InvokeScriptEvent", "CallParentDamage", "TransferScriptValue",
        "NewScriptFrame", "DeleteScriptFrame", "TransferScriptArgument", "InvokeScriptFrame", "ComponentKind",
        "ObjectKind", "GetObjectName", "LoadAsset", "GetComponentName", "AddComponent", "DestroyComponent", "GetStaticMesh",
        "BeginLoadAsset", "PollLoadAsset", "ReleaseLoadAsset", "ReadWorldClock",
        "ReadInputKey", "ReadPlayerView", "GetPlayerPawn", "AddMovementInput", "AddLookInput",
        "FindActorByTag", "QueryCollision", "SetOverlapSink",
        "BindInputAction", "UnbindInputAction", "AddInputMapping", "RemoveInputMapping",
        "PlayerActorKind", "ReadLocalController", "ReadPossession", "ChangePossession",
        "ReadControlRotation", "WriteControlRotation", "AddActorLookInput", "ReadPawnControl", "AddPawnMovementInput",
        "CharacterBody", "CharacterCanJump", "CharacterJump", "CharacterLaunch", "ReadCharacterMovementState",
        "CharacterMaxWalkSpeed", "CharacterJumpZVelocity"
    ];

    // Append new adapters after reflected members so their existing slot numbers stay stable.
    internal static readonly string[] TrailingAdapters =
        ["UpdateComponentTag", "ReadHudSize", "SubmitHud", "SetPhysicsAxisLocks", "SetNavigationRelevance",
         "PlaySound2D", "AddRuntimeInputMapping", "SetControllerInput",
         "HasLaunchFlag", "GetSavedDirectory", "RequestGameScreenshot", "SendPlayerKey", "RequestGameExit",
         "ReadActorClassProperty", "ReadMapPackageName", "MountIoStoreChunk", "OpenGameLevel",
         "GetObjectClassPath", "GetObjectPath", "NewManagedObject", "ReadManagedObjectType", "AddManagedComponent", "ManagedWidget",
         "BlueprintMember", "ReadDataTable", "AddNamedComponent", "NetworkSubobject", "ConnectToServer", "BindAnimation", "CreateMoveSequence", "ProjectNavigation", "AbilityCommand", "PrimaryAssetPath", "BeginPrimaryAsset", "LatentAction", "AbilityAttribute", "InsertBehaviorTask", "Perception", "BindViewField", "SweepManagedObjects", "GetActorLocations", "FindNamedComponent"];

    internal sealed record Conversion(string Parameters, string Native, string Declaration, string Body,
        string? GenericDeclaration = null, string? GenericBody = null);

    internal static void EmitNative(StringBuilder code, WorldBinding[] methods, ComponentDefinition[] components)
    {
        var reflected = components.Select((c, i) => (c, Kind: i + 1)).Where(p => p.c.Module != null)
            .ToDictionary(p => p.c.Name, p => p.Kind, StringComparer.Ordinal);
        // UE 5.7 exposes StaticMesh as BlueprintReadOnly with an inline C++ getter, not a UFUNCTION.
        code.AppendLine("""
            static int32 CDECL GetStaticMesh(uint64 Key, uint64* Out)
            {
                UStaticMeshComponent* Target = Cast<UStaticMeshComponent>(ResolveActorComponent(Key));
                if (!Target) return -1;
                return TrackObject(Target->GetStaticMesh().Get(), Out);
            }
            static int32 CDECL SetPhysicsAxisLocks(uint64 Key, uint8 Translation, uint8 Rotation)
            {
                UPrimitiveComponent* Target = ResolvePrimitiveComponent(Key);
                if (!Target) return -1;
                if (Translation > 7 || Rotation > 7) return -2;
                FBodyInstance* Body = Target->GetBodyInstance(NAME_None, false);
                if (!Body || Body->WeldParent) return -3;
                Body->bLockXTranslation = (Translation & 1) != 0;
                Body->bLockYTranslation = (Translation & 2) != 0;
                Body->bLockZTranslation = (Translation & 4) != 0;
                Body->bLockXRotation = (Rotation & 1) != 0;
                Body->bLockYRotation = (Rotation & 2) != 0;
                Body->bLockZRotation = (Rotation & 4) != 0;
                Body->SetDOFLock(EDOFMode::SixDOF);
                return 0;
            }
            static int32 CDECL SetNavigationRelevance(uint64 Key, uint8 Enabled)
            {
                UActorComponent* Target = ResolveActorComponent(Key);
                if (!Target) return -1;
                if (Enabled > 1) return -2;
                Target->SetCanEverAffectNavigation(Enabled != 0);
                return 0;
            }
            static int32 CDECL UpdateComponentTag(uint64 Key, const TCHAR* Text, int32 Length, uint8 Add, uint8* Changed)
            {
                UActorComponent* Target = ResolveActorComponent(Key);
                if (!Target) return -1;
                if (!Text || Length <= 0 || Length >= NAME_SIZE || Add > 1 || !Changed) return -2;
                const FStringView Value(Text, Length);
                int32 NullIndex;
                if (Value.FindChar(0, NullIndex) || Value.Equals(TEXT("None"), ESearchCase::IgnoreCase) ||
                    !FName::IsValidXName(Value, INVALID_NAME_CHARACTERS)) return -2;
                // An unsuccessful removal must not intern a name or remove a NAME_None placeholder.
                const FName Tag(Length, Text, Add ? FNAME_Add : FNAME_Find);
                auto& Tags = Target->ComponentTags;
                const int32 Before = Tags.Num();
                if (Add) Tags.AddUnique(Tag);
                else if (!Tag.IsNone()) Tags.Remove(Tag);
                *Changed = Tags.Num() != Before ? 1 : 0;
                return 0;
            }
            """);
        foreach (var binding in methods)
        {
            Method method = binding.Method;
            var conversion = binding.Code;
            string resolve = method.Owner switch
            {
                "AActor" => "ResolveActor(Key)",
                "UActorComponent" => "ResolveActorComponent(Key)",
                "USceneComponent" => "ResolveSceneComponent(Key)",
                "UPrimitiveComponent" => "ResolvePrimitiveComponent(Key)",
                "UMaterialInstanceDynamic" => "Cast<UMaterialInstanceDynamic>(ResolveTrackedObject(Key))",
                _ => $"Cast<{method.Owner}>(ResolveActorComponent(Key))"
            };
            string arguments = conversion.Parameters.Length == 0 ? "" : ", " + conversion.Parameters;
            code.AppendLine($"static int32 CDECL {method.Owner}_{method.Name}(uint64 Key{arguments})");
            code.AppendLine("{");
            if (method.LibraryModule is { } module)
            {
                code.AppendLine("    if (!IsInGameThread() || !Key || Key != WorldId || !BoundWorld.IsValid() || BoundWorld->bIsTearingDown) return -1;");
                code.AppendLine($"    UClass* Owner = FindObject<UClass>(FTopLevelAssetPath(TEXT(\"/Script/{module}\"), TEXT(\"{method.Owner[1..]}\")));");
                code.AppendLine("    if (!Owner || !Owner->IsChildOf(UBlueprintFunctionLibrary::StaticClass())) return -3;");
                code.AppendLine("    UObject* Target = Owner->GetDefaultObject();");
                code.AppendLine("    if (!IsValid(Target)) return -3;");
            }
            else if (reflected.TryGetValue(method.Owner, out int kind))
            {
                code.AppendLine("    UActorComponent* Target = ResolveActorComponent(Key);");
                code.AppendLine("    if (!Target) return -1;");
                code.AppendLine($"    UClass* Owner = ResolveComponentClass({kind});");
                code.AppendLine("    if (!Owner || !Target->IsA(Owner)) return -3;");
            }
            else
            {
                code.AppendLine($"    {method.Owner}* Target = {resolve};");
                code.AppendLine("    if (!Target) return -1;");
            }
            // The lifespan timer destroys the actor directly in UE. Apply DestroyActor's ownership check here too.
            if (method is ("AActor", "SetLifeSpan", "void", ["float"]))
            {
                code.AppendLine("    if (!OwnsActor(Key)) return -3;");
            }
            code.AppendLine($"    {conversion.Native}");
            code.AppendLine("    return 0;");
            code.AppendLine("}");
        }
    }

    internal static void EmitManaged(StringBuilder code, WorldBinding[] methods)
    {
        code.AppendLine("\npublic sealed partial class ActorWorld\n{");
        int tail = Adapters.Length + methods.Length;
        if (methods.Any(m => m.Method.LibraryModule != null))
            code.AppendLine("    internal uint LibraryMount => _mount;");
        code.AppendLine($"    internal const int FunctionCount = {tail + TrailingAdapters.Length};");
        for (int i = 0; i < Adapters.Length; i++)
        {
            code.AppendLine($"    internal const int {Adapters[i]}Slot = {i};");
        }
        for (int i = 0; i < TrailingAdapters.Length; i++)
        {
            code.AppendLine($"    internal const int {TrailingAdapters[i]}Slot = {tail + i};");
        }
        // Slots vary with the UHT surface. Only known engine queries can run
        // before a DLL replacement commits, never arbitrary reflected getters.
        var queries = methods.Select((binding, index) => (binding.Method, Slot: Adapters.Length + index))
            .Where(p => p.Method.LibraryModule == null && p.Method.Key is
                "AActor.K2_GetActorLocation" or "AActor.K2_GetActorRotation" or "AActor.GetActorScale3D" or
                "AActor.GetTransform" or "AActor.GetVelocity" or "AActor.GetActorForwardVector" or
                "AActor.GetActorRightVector" or "AActor.GetActorUpVector" or "AActor.GetOwner" or
                "AActor.ActorHasTag" or "AActor.GetAttachParentActor" or "AActor.GetComponentByClass" or
                "AActor.K2_GetComponentsByClass" or "AActor.GetComponentsByTag" or "AActor.FindComponentByTag" or
                "AActor.GetActorEnableCollision" or "AActor.IsActorTickEnabled" or "AActor.HasAuthority" or
                "UActorComponent.GetOwner" or "UActorComponent.ComponentHasTag" or "UActorComponent.IsActive" or
                "USceneComponent.GetAttachParent" or "USceneComponent.K2_GetComponentLocation" or
                "USceneComponent.K2_GetComponentRotation" or "USceneComponent.K2_GetComponentScale" or
                "USceneComponent.GetRelativeTransform" or "USceneComponent.IsVisible")
            .Select(p => p.Slot).ToArray();
        string allowed = queries.Length == 0 ? "false" : "slot is " + string.Join(" or ", queries);
        code.AppendLine($"    private static bool GeneratedRecoveryQuery(int slot) => {allowed};");
        code.AppendLine("}");
        foreach (var group in methods.GroupBy(m => m.Proxy))
        {
            bool library = group.First().Method.LibraryModule != null;
            string modifier = library ? "static " : group.Key == "UMaterialInstanceDynamic" ? "sealed " : "";
            code.AppendLine($"\npublic {modifier}unsafe partial class {group.Key}\n{{");
            foreach (var binding in group)
            {
                var conversion = binding.Code;
                string scope = library ? "static " : "";
                code.AppendLine($"    public {scope}{conversion.Declaration}\n    {{\n        {conversion.Body}\n    }}");
                if (conversion.GenericDeclaration != null)
                {
                    code.AppendLine($"    public {conversion.GenericDeclaration}\n    {{\n        {conversion.GenericBody}\n    }}");
                }
                // Only emit convenience overloads for methods enabled in this project's API.
                if (binding.Method is ("UPhysicsHandleComponent", "GrabComponentAtLocation", "void",
                    ["UPrimitiveComponent*", "FName", "FVector"]))
                {
                    code.AppendLine("""
                            public void GrabComponentAtLocation(UPrimitiveComponent component, FVector grabLocation)
                                => GrabComponentAtLocation(component, string.Empty, grabLocation);
                        """);
                }
                if (binding.Method is ("UPhysicsHandleComponent", "GrabComponentAtLocationWithRotation", "void",
                    ["UPrimitiveComponent*", "FName", "FVector", "FRotator"]))
                {
                    code.AppendLine("""
                            public void GrabComponentAtLocationWithRotation(UPrimitiveComponent component, FVector location, FRotator rotation)
                                => GrabComponentAtLocationWithRotation(component, string.Empty, location, rotation);
                        """);
                }
            }
            code.AppendLine("}");
        }
        code.AppendLine("""

            public unsafe partial class UStaticMeshComponent
            {
                public UStaticMesh? GetStaticMesh()
                {
                    ulong key;
                    var call = (delegate* unmanaged[Cdecl]<ulong, ulong*, int>)_world.Function(ActorWorld.GetStaticMeshSlot);
                    Check(call(_key, &key));
                    return _world.GetObjectProxy<UStaticMesh>(key);
                }
            }
            """);
    }

    internal static Conversion? TryConvert(Method method, int slot, EnumCatalog enums, IReadOnlySet<string> components)
    {
        if (method.Owner == "AActor" && method.Args.Contains("TSubclassOf<UActorComponent>"))
        {
            return ComponentQueryEmitter.TryConvert(method, slot);
        }
        if (method.Owner == "UMaterialInstanceDynamic")
        {
            return DirectEmitter.TryConvert(method, slot, enums, components);
        }
        if (method.Owner == "UBoxComponent" && method.Name == "SetBoxExtent")
        {
            return method.Result == "void" && method.Args is ["FVector", "bool"] ? SetBoxExtent(slot) : null;
        }
        var (owner, name, result, args) = method;
        string managed = name.StartsWith("K2_", StringComparison.Ordinal) ? name[3..] : name;
        string key = owner == "AActor" ? "Id.Key" : "_key";
        return (result, args) switch
        {
            ("FRotator", []) => new("double* Out", $"const FRotator Rotation = Target->{name}();\n" +
                "    Out[0] = Rotation.Pitch; Out[1] = Rotation.Yaw; Out[2] = Rotation.Roll;",
                $"FRotator {managed}()", $"return _world.ReadValue<FRotator>({slot}, {key});"),
            ("bool", ["FRotator", "bool"]) when owner == "AActor" && name == "K2_SetActorRotation" =>
                new("const double* Rotation, uint8 Teleport, uint8* Out",
                    "*Out = Target->K2_SetActorRotation(FRotator(Rotation[0], Rotation[1], Rotation[2]), Teleport != 0) ? 1 : 0;",
                    "bool SetActorRotation(FRotator rotation, bool teleportPhysics = false)",
                    $"return Rotate({slot}, rotation, teleportPhysics);"),
            ("bool", ["FName"]) when name is "ActorHasTag" or "ComponentHasTag" or "DoesSocketExist" =>
                new("const TCHAR* Text, int32 Length, uint8* Out",
                "if (!Text || Length <= 0 || Length >= NAME_SIZE) return -2;\n" +
                "    const FName Name(Length, Text, FNAME_Find);\n" +
                $"    *Out = !Name.IsNone() && Target->{name}(Name) ? 1 : 0;",
                $"bool {managed}(string name)", $"return _world.QueryName({slot}, {key}, name);"),
            ("float" or "int32", []) => ReadNumber(name, managed, result, key, slot),
            ("void", ["float"]) when owner == "AActor" => new("float Value", $"Target->{name}(Value);",
                $"void {managed}(float value)", $"WriteFloat({slot}, value);"),
            ("FVector", []) => new("FOrbitVector* Out", $"*Out = FromVector(Target->{name}());",
                $"FVector {managed}()", $"return ReadVector({slot});"),
            ("void", ["FVector"]) => new("const FOrbitVector* Value", $"Target->{name}(ToVector(*Value));",
                $"void {managed}(FVector value)", $"WriteVector({slot}, value);"),
            ("void", ["bool", "bool"]) when owner == "USceneComponent" && name == "SetVisibility" =>
                new("uint8 Visible, uint8 Propagate", "Target->SetVisibility(Visible != 0, Propagate != 0);",
                    "void SetVisibility(bool visible, bool propagateToChildren = false)",
                    $"WriteVisibility({slot}, visible, propagateToChildren);"),
            ("bool", []) => new("uint8* Out", $"*Out = Target->{name}() ? 1 : 0;",
                $"bool {managed}()", $"return ReadBool({slot});"),
            ("void", ["bool"]) when owner == "AActor" => new("uint8 Value", $"Target->{name}(Value != 0);",
                $"void {managed}(bool value)", $"WriteBool({slot}, value);"),
            ("AActor*", []) when owner == "AActor" => new("uint64* Out", $"AActor* Value = Target->{name}();\n" +
                "    *Out = BorrowActor(Value);\n    if (Value && !*Out) return -3;",
                $"AActor? {managed}()", $"return ReadActor({slot});"),
            ("void", ["AActor*"]) when owner == "AActor" && name == "SetOwner" =>
                new("uint64 Value", "AActor* Owner = Value ? ResolveActor(Value) : nullptr;\n" +
                    "    if (Value && !Owner) return -1;\n    if (Owner && Owner->IsOwnedBy(Target)) return -2;\n" +
                    "    Target->SetOwner(Owner);",
                    "void SetOwner(AActor? owner)", $"WriteActor({slot}, owner);"),
            ("float", ["const AActor*"]) when owner == "AActor" => new("uint64 Value, float* Out",
                "AActor* Other = ResolveActor(Value);\n    if (!Other) return -1;\n" +
                $"    *Out = Target->{name}(Other);", $"float {managed}(AActor other)",
                $"return ReadFloat({slot}, other);"),
            _ => MotionEmitter.TryConvert(method, slot) ?? ArrayEmitter.TryConvert(method, slot) ??
                DirectEmitter.TryConvert(method, slot, enums, components)
        };
    }

    private static Conversion SetBoxExtent(int slot)
    {
        return new("const FOrbitVector* Extent, uint8 UpdateOverlaps",
            "if (!Extent || !FMath::IsFinite(Extent->X) || !FMath::IsFinite(Extent->Y) || !FMath::IsFinite(Extent->Z) ||\n" +
            "        Extent->X < 0 || Extent->Y < 0 || Extent->Z < 0) return -2;\n" +
            "    Target->SetBoxExtent(ToVector(*Extent), UpdateOverlaps != 0);",
            "void SetBoxExtent(FVector extent, bool updateOverlaps = true)",
            "extent.Validate();\n" +
            "        if (extent.X < 0 || extent.Y < 0 || extent.Z < 0) throw new ArgumentOutOfRangeException(nameof(extent));\n" +
            $"        var call = (delegate* unmanaged[Cdecl]<ulong, FVector*, byte, int>)_world.Function({slot});\n" +
            "        Check(call(_key, &extent, updateOverlaps ? (byte)1 : (byte)0));");
    }

    private static Conversion ReadNumber(string name, string managed, string result, string key, int slot)
    {
        string type = result == "int32" ? "int" : "float";
        return new($"{result}* Out", $"*Out = Target->{name}();",
            $"{type} {managed}()", $"return _world.ReadValue<{type}>({slot}, {key});");
    }
}
