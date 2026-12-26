using System.Reflection;

namespace Orbit.Bindings;

/// <summary>
/// Game-owned mapping from a managed contract to compatible Blueprint views.
/// Bind in priority order, most specific first. No world or game type is registered globally.
/// </summary>
public sealed class BlueprintContract<TContract, TTarget> where TContract : class where TTarget : class
{
    private readonly record struct Binding(string Path, Func<TTarget, TContract> Wrap);
    private readonly Binding[] _bindings;

    public BlueprintContract() : this([]) { }

    private BlueprintContract(Binding[] bindings) => _bindings = bindings;

    /// <summary>Returns a new mapping with this implementation as the last fallback.</summary>
    public BlueprintContract<TContract, TTarget> Bind<TView>()
        where TView : BlueprintProxy, TContract, INativeView<TView, TTarget>
    {
        string? path = typeof(TView).GetCustomAttribute<BlueprintProxyAttribute>()?.ClassPath;
        if (string.IsNullOrWhiteSpace(path))
            throw new ArgumentException($"Expected [BlueprintProxy] on {typeof(TView).FullName}.");
        if (_bindings.Any(binding => binding.Path == path))
            throw new InvalidOperationException($"Duplicate binding for {typeof(TContract).FullName} on {path}.");
        return new([.. _bindings, new Binding(path, static target => TView.Wrap(target))]);
    }

    /// <summary>Returns null for null or incompatible targets. Lifetime and game-thread checks still apply.</summary>
    public TContract? TryResolve(TTarget? target)
    {
        if (target is null) return null;
        foreach (var binding in _bindings)
            if (BlueprintProxy.Matches(target, binding.Path)) return binding.Wrap(target);
        return null;
    }

    /// <summary>Resolve a required contract or report the incompatible target and expected views.</summary>
    public TContract Resolve(TTarget target)
    {
        ArgumentNullException.ThrowIfNull(target);
        if (TryResolve(target) is { } implementation) return implementation;
        string? actual = target switch
        {
            AActor actor => actor.GetClassPath(),
            UObject obj => obj.GetClassPath(),
            _ => target.GetType().FullName
        };
        string expected = _bindings.Length == 0 ? "no views bound" : string.Join(", ", _bindings.Select(b => b.Path));
        throw new InvalidOperationException($"No {typeof(TContract).FullName} implementation for {actual} ({expected}).");
    }
}
