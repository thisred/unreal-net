namespace Orbit.Generator;

internal sealed record WorldBinding(Method Method, string Proxy, ActorEmitter.Conversion Code);
internal sealed record CoverageRow(string Owner, string Name, string Signature, string Status,
    string Reason, string? Proxy = null, string? Declaration = null, int? Slot = null, string? GenericDeclaration = null);
internal sealed record BindingPlan(WorldBinding[] Bindings, CoverageRow[] Coverage);

internal static class WorldPlanner
{
    private static readonly HashSet<string> Proxies = new(StringComparer.Ordinal)
    {
        "AActor", "UActorComponent", "USceneComponent", "UPrimitiveComponent", "UBoxComponent", "UCameraComponent",
        "UStaticMeshComponent", "UPhysicsHandleComponent", "UMaterialInstanceDynamic"
    };

    internal static bool IsWorld(Method method)
    {
        return Proxies.Contains(method.Owner);
    }

    internal static BindingPlan Create(IEnumerable<Method> methods, IEnumerable<Method> required, string[] owners,
        EnumCatalog enums, ComponentDefinition[] componentTypes)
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
        foreach (string proxy in Proxies)
        {
            if (!ancestry.ContainsKey(proxy))
            {
                throw new InvalidDataException($"Missing component proxy {proxy}. Run Export-Uht.ps1.");
            }
        }

        var enabled = new HashSet<string>(StringComparer.Ordinal);
        var candidates = methods.Where(IsWorld).OrderBy(m => ancestry[m.Owner].Length).ThenBy(m => m.Key, StringComparer.Ordinal)
            .ThenBy(Signature, StringComparer.Ordinal).ToArray();
        foreach (string owner in owners)
        {
            if (!Proxies.Contains(owner) || !enabled.Add(owner) || !candidates.Any(m => m.Owner == owner))
            {
                throw new InvalidDataException($"Unknown, missing or repeated automatic owner {owner}. Run Export-Uht.ps1.");
            }
        }
        var ambiguous = candidates.GroupBy(m => m.Key).Where(g => g.Count() > 1).Select(g => g.Key).ToHashSet();
        var bindings = new List<WorldBinding>();
        var coverage = new List<CoverageRow>();
        var pinned = required.ToArray();
        var keys = pinned.Select(m => m.Key).ToHashSet(StringComparer.Ordinal);
        var names = new HashSet<string>(StringComparer.Ordinal)
        {
            "AActor.GetRootComponent", "AActor.IsValid", "AActor.Destroy", "AActor.GetClassPath",
            "AActor.FindSceneComponent", "AActor.TakeDamage", "AActor.Id", "AActor.AddComponent", "AActor.FindComponent",
            "UActorComponent.IsValid", "UActorComponent.NativeKey", "UActorComponent.GetNativeKey",
            "UActorComponent.GetName", "UActorComponent.Id",
            "UActorComponent.DestroyComponent", "USceneComponent.AttachTo", "UStaticMeshComponent.GetStaticMesh",
            "UPrimitiveComponent.SubscribeOverlap"
        };
        // A pinned derived method can precede its base. Siblings may still declare the same name.
        var related = Proxies.ToDictionary(proxy => proxy, proxy => Proxies.Where(other =>
            ancestry[proxy].Contains(other) || ancestry[other].Contains(proxy)).ToArray());

        // The required API keeps its declared order. Discovery must be independent of UHT iteration order.
        foreach (var method in pinned.Concat(candidates.Where(m => !keys.Contains(m.Key))))
        {
            bool explicitBinding = keys.Contains(method.Key);
            string proxy = method.Owner;
            int slot = ActorEmitter.Adapters.Length + bindings.Count;
            string? reason = Policy(method, enabled, ambiguous, explicitBinding);
            var code = reason == null ? ActorEmitter.TryConvert(method, slot, enums) : null;
            if (reason == null && code == null)
            {
                reason = DirectEmitter.Explain(method, enums);
            }
            if (reason == null)
            {
                string name = code!.Declaration.Split('(')[0].Split(' ')[^1];
                if (related[proxy].Any(owner => names.Contains(owner + "." + name)))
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

        return new(bindings.ToArray(), coverage.OrderBy(r => r.Owner, StringComparer.Ordinal)
            .ThenBy(r => r.Name, StringComparer.Ordinal).ThenBy(r => r.Signature, StringComparer.Ordinal).ToArray());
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
        if (method.Name == "K2_GetRootComponent") return "已有手写代理 GetRootComponent";
        return null;
    }

    private static string Signature(Method method)
    {
        return $"{method.Result} {method.Name}({string.Join(", ", method.Args)})";
    }
}
