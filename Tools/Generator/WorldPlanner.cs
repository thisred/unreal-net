namespace Orbit.Generator;

internal sealed record WorldBinding(Method Method, string Proxy, ActorEmitter.Conversion Code, ComponentProperty? Property = null);
internal sealed record CoverageRow(string Owner, string Name, string Signature, string Status,
    string Reason, string? Proxy = null, string? Declaration = null, int? Slot = null, string? GenericDeclaration = null)
{
    public string Module { get; init; } = "Engine";
    public bool IsLibrary { get; init; }
}
internal sealed record FrameBinding(string Owner, string Module, NativeMember Function);
internal sealed record BindingPlan(WorldBinding[] Bindings, CoverageRow[] Coverage, FrameBinding[] FrameCalls);

internal static class WorldPlanner
{
    internal static bool IsPanel(string owner) => owner is "UWidget" or "UButton" or "UProgressBar" or "UTextBlock";

    internal static BindingPlan Create(IEnumerable<Method> methods, IEnumerable<Method> required, string[] owners,
        EnumCatalog enums, ComponentDefinition[] componentTypes, ComponentProperty[] properties, bool automaticComponents)
    {
        var ancestry = new Dictionary<string, string[]>(StringComparer.Ordinal)
        {
            ["AActor"] = ["AActor"],
            ["UMaterialInstanceDynamic"] = ["UMaterialInstanceDynamic"],
            ["UObject"] = []
        };
        foreach (var type in componentTypes)
        {
            ancestry[type.Name] = [type.Name, .. ancestry[type.Parent]];
        }
        ancestry.Remove("UObject");
        var candidates = methods.Where(m => !IsPanel(m.Owner)).ToArray();
        var libraries = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var library in candidates.Where(m => m.LibraryModule != null).GroupBy(m => m.Owner))
        {
            string module = library.First().LibraryModule!;
            if (!automaticComponents || !library.Key.StartsWith('U') || library.Key.Length < 2 ||
                !DirectEmitter.Identifier(library.Key) || !DirectEmitter.Identifier(module) ||
                library.Any(m => m.LibraryModule != module) || !ancestry.TryAdd(library.Key, [library.Key]))
                throw new InvalidDataException($"Invalid function library {library.Key}.");
            libraries.Add(library.Key, module);
        }
        foreach (var method in candidates)
        {
            if (method.LibraryModule != libraries.GetValueOrDefault(method.Owner))
                throw new InvalidDataException($"Inconsistent function library {method.Owner}.");
            if (!ancestry.ContainsKey(method.Owner))
            {
                throw new InvalidDataException($"Missing component proxy {method.Owner}. Run Export-Uht.ps1.");
            }
        }

        var enabled = new HashSet<string>(StringComparer.Ordinal);
        foreach (string owner in owners)
        {
            if (!ancestry.ContainsKey(owner) || !enabled.Add(owner) || !candidates.Any(m => m.Owner == owner))
            {
                throw new InvalidDataException($"Unknown, missing or repeated automatic owner {owner}. Run Export-Uht.ps1.");
            }
        }
        var ambiguous = candidates.GroupBy(m => m.Key).Where(g => g.Count() > 1).Select(g => g.Key).ToHashSet();
        var bindings = new List<WorldBinding>();
        var frames = new List<FrameBinding>();
        var coverage = new List<CoverageRow>();
        var pinned = required.ToArray();
        var keys = pinned.Select(m => m.Key).ToHashSet(StringComparer.Ordinal);
        var names = new HashSet<string>(StringComparer.Ordinal)
        {
            "AActor.GetRootComponent", "AActor.IsValid", "AActor.Destroy", "AActor.GetClassPath",
            "AActor.FindSceneComponent", "AActor.TakeDamage", "AActor.Id", "AActor.AddComponent", "AActor.FindComponent",
            "AActor.FindComponentByName", "AActor.GetBoundComponent",
            "UActorComponent.IsValid", "UActorComponent.NativeKey", "UActorComponent.GetNativeKey",
            "UActorComponent.GetName", "UActorComponent.Id", "UActorComponent.Check", "UActorComponent.CreateProxy",
            "UActorComponent.AddComponentTag", "UActorComponent.RemoveComponentTag", "UActorComponent.UpdateComponentTag",
            "UActorComponent.ReadBool", "UActorComponent.ReadVector", "UActorComponent.WriteVector", "USceneComponent.WriteVisibility",
            "UActorComponent.DestroyComponent", "USceneComponent.AttachTo", "UStaticMeshComponent.GetStaticMesh",
            "UPrimitiveComponent.SubscribeOverlap", "UPrimitiveComponent.SetPhysicsAxisLocks",
            "UActorComponent.SetCanEverAffectNavigation"
        };
        // A pinned derived method can precede its base. Siblings may still declare the same name.
        var related = ancestry.ToDictionary(pair => pair.Key, pair => pair.Value.ToHashSet(StringComparer.Ordinal));
        foreach (var (proxy, parents) in ancestry)
        {
            foreach (var parent in parents) related[parent].Add(proxy);
        }
        var components = componentTypes.Where(t => t.Module == null).Select(t => t.Name).ToHashSet(StringComparer.Ordinal);
        var external = componentTypes.Where(t => t.Module != null).ToDictionary(t => t.Name, t => t.Module!, StringComparer.Ordinal);
        if (automaticComponents)
        {
            enabled.UnionWith(components);
            enabled.UnionWith(external.Keys);
            enabled.UnionWith(libraries.Keys);
        }
        bool Conflicts(string proxy, string name) =>
            name == proxy || name is "GetType" or "ToString" or "GetHashCode" or "Equals" or "MemberwiseClone" or "Finalize" or "ReferenceEquals" ||
            related[proxy].Any(owner => names.Contains(owner + "." + name));

        // The required API keeps its declared order. Discovery must be independent of UHT iteration order.
        var discovered = candidates.Where(m => !keys.Contains(m.Key)).OrderBy(m => ancestry[m.Owner].Length)
            .ThenBy(m => m.Key, StringComparer.Ordinal).ThenBy(Signature, StringComparer.Ordinal);
        foreach (var method in pinned.Concat(discovered))
        {
            bool explicitBinding = keys.Contains(method.Key);
            string proxy = method.Owner;
            int slot = ActorEmitter.Adapters.Length + bindings.Count;
            string? reason = Policy(method, enabled, ambiguous, explicitBinding);
            bool reflected = method.LibraryModule != null || external.ContainsKey(method.Owner);
            var code = reason != null ? null : reflected
                ? DirectEmitter.TryConvert(method, slot, enums, components, reflected: true)
                : ActorEmitter.TryConvert(method, slot, enums, components);
            if (reason == null && code == null)
            {
                // Direct wrappers retain their validation and slot order. A reflected fallback
                // must pass the same policy and have an exact UHT descriptor, including ref/out.
                if (automaticComponents && !explicitBinding && method.Frame is { Parameters: not null } frame &&
                    method.LibraryModule == null && frame.Name == method.Name && frame.Parameters.Length == method.Args.Length &&
                    frame.Parameters.Length <= 16 && (components.Contains(proxy) || external.ContainsKey(proxy)) &&
                    !Conflicts(proxy, frame.Name))
                {
                    names.Add(proxy + "." + frame.Name);
                    frames.Add(new(proxy, external.GetValueOrDefault(proxy) ?? "Engine", frame));
                    coverage.Add(new(proxy, frame.Name, Signature(method), "automatic", "共享反射调用",
                        proxy, ManagedEmitter.FrameDeclaration(frame)));
                    continue;
                }
                reason = reflected ? "跨模块反射调用尚未适配此签名" : DirectEmitter.Explain(method, enums, components);
            }
            if (reason == null)
            {
                string name = code!.Declaration.Split('(')[0].Split(' ')[^1];
                if (Conflicts(proxy, name))
                {
                    reason = "与代理已有成员同名 · " + name;
                }
                else
                {
                    names.Add(proxy + "." + name);
                }
            }
            if (reason != null)
            {
                if (explicitBinding)
                {
                    throw new InvalidDataException($"Required {method.Key} {Signature(method)}: {reason}");
                }
                coverage.Add(new(method.Owner, method.Name, Signature(method), "skipped", reason));
                continue;
            }
            bindings.Add(new(method, proxy, code!));
            coverage.Add(new(method.Owner, method.Name, Signature(method), explicitBinding ? "required" : "automatic",
                method.Args.Contains("out FHitResult&") ? "传入 out FHitResult 开启 Sweep" : "",
                proxy, code!.Declaration, slot, code.GenericDeclaration));
        }

        var methodKeys = candidates.Select(m => m.Key).ToHashSet(StringComparer.Ordinal);
        foreach (var field in properties)
        {
            string signature = $"UPROPERTY {field.Type} {field.Name}";
            if (automaticComponents && field.Key is
                "UCharacterMovementComponent.bIgnoreClientMovementErrorChecksAndCorrection" or
                "UCharacterMovementComponent.bServerAcceptClientAuthoritativePosition" or
                "UCharacterMovementComponent.bClientIgnoreMovementCorrections" or
                "UDecalComponent.bDestroyOwnerAfterFade")
            {
                coverage.Add(new(field.Owner, field.Name, signature, "skipped", "涉及网络移动校验或所属 Actor 的生命周期"));
                continue;
            }
            if (Conflicts(field.Owner, field.Name) || methodKeys.Contains(field.Key))
            {
                if (!automaticComponents)
                    throw new InvalidDataException($"Conflicting component property {field.Key}.");
                coverage.Add(new(field.Owner, field.Name, signature, "skipped", "与代理已有成员同名 · " + field.Name));
                continue;
            }
            names.Add(field.Key);
            int slot = ActorEmitter.Adapters.Length + bindings.Count;
            var binding = field.Bind(slot, reflected: external.ContainsKey(field.Owner));
            bindings.Add(binding);
            string access = field.Writable ? "{ get; set; }" : "{ get; }";
            coverage.Add(new(field.Owner, field.Name, signature, automaticComponents ? "automatic" : "required",
                "", field.Owner, binding.Code.Declaration + " " + access, slot));
        }
        var rows = coverage.Select(row => row with
        {
            Module = libraries.GetValueOrDefault(row.Owner) ?? external.GetValueOrDefault(row.Owner) ?? "Engine",
            IsLibrary = libraries.ContainsKey(row.Owner)
        });
        return new(bindings.ToArray(), rows.OrderBy(r => r.Owner, StringComparer.Ordinal)
            .ThenBy(r => r.Name, StringComparer.Ordinal).ThenBy(r => r.Signature, StringComparer.Ordinal).ToArray(), frames.ToArray());
    }

    private static string? Policy(Method method, HashSet<string> owners, HashSet<string> ambiguous, bool required)
    {
        if (!required && !owners.Contains(method.Owner)) return "未启用此类型";
        if (ambiguous.Contains(method.Key)) return "同名重载需要显式消歧";
        if (method.ParameterNames == null || method.Args.Length != method.ParameterNames.Length)
            return "缺少参数元数据，请重新运行 UHT";
        if (method.Deprecated) return "UE 已弃用";
        if (method.Networked) return "RPC 需要网络语义适配";
        if (method.InternalOnly || !method.BlueprintCallable) return "未向蓝图公开调用";
        if (!method.Exposed) return "未确认原生导出或内联定义";
        if (method.Name is "K2_DestroyActor" or "K2_DestroyComponent")
            return "销毁操作由对象注册表管理";
        if (method is { Owner: "UMovementComponent", Name: "SetUpdatedComponent" })
            return "切换移动目标需校验角色及所属组件";
        if (method is { Owner: "UProjectileMovementComponent", Name: "SetInterpolatedComponent" })
            return "插值目标不能是当前模拟组件";
        if (method is { Owner: "UFXSystemComponent", Name: "ReleaseToPool" })
            return "组件池回收需要同步对象注册表";
        if (method is { Owner: "UDecalComponent", Name: "SetFadeOut" })
            return "淡出后销毁所属 Actor 需要所有权检查";
        if (method is { Owner: "USynthComponentMonoWaveTable",
                Name: "RefreshWaveTable" or "RefreshAllWaveTables" or "SetCurveValue" or "SetCurveTangent" })
            return "波表操作需要校验预设、曲线和关键帧索引";
        if (method is { Owner: "UPaperTileMapComponent", Name: "CreateNewTileMap" or "ResizeMap" })
            return "瓦片地图分配需要校验尺寸和单元格总数";
        if (method is { Owner: "UWaterBodyComponent" or "UWaterBodyRiverComponent",
                Name: "SetAudioIntensityAtSplineInputKey" or "SetWaterVelocityAtSplineInputKey" or
                      "SetRiverDepthAtSplineInputKey" or "SetRiverWidthAtSplineInputKey" })
            return "写入水体样条需要验证曲线非空且输入键对应有效控制点";
        if (method.Name == "K2_GetRootComponent") return "已有手写代理 GetRootComponent";
        return null;
    }

    private static string Signature(Method method)
    {
        return $"{method.Result} {method.Name}({string.Join(", ", method.Args)})";
    }
}
