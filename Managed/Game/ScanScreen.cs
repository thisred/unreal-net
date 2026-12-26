using Orbit.Bindings;
using Orbit.Contracts;

namespace Orbit.Game;

public sealed class ScanScreen(OrbitPanel view, ScanState state) : IScanScreen
{
    private const uint Amber = 0xFFBD72;
    private ActorClass? _targetClass;
    private UStaticMesh? _model;
    private UMaterial? _baseMaterial;
    private UTexture2D? _pattern;
    private CancellationTokenSource? _patternLoad;
    public int Version { get; } = ScanRules.Version;
    public ulong BindingSchema { get; } = OrbitPanel.Schema;

    public void Prepare()
    {
        if (view.World is { } world)
        {
            _targetClass = world.LoadActorClass(ScanRules.TargetClass);
            _model = world.Load<UStaticMesh>(ScanRules.MeshPath);
            _baseMaterial = world.Load<UMaterial>("/Game/Orbit/Signals/M_Signal");
        }
    }

    public void Open()
    {
        view.Scan.OnClicked += Scan;
        view.Reset.OnClicked += Reset;
        Refresh();
        if (Version == 2 && view.World is { } scene)
        {
            _patternLoad = new CancellationTokenSource();
            _ = LoadPatternAsync(scene, _patternLoad.Token);
        }
    }

    private async Task LoadPatternAsync(ActorWorld world, CancellationToken cancellationToken)
    {
        try
        {
            _pattern = await world.LoadAsync<UTexture2D>("/Game/Orbit/Signals/T_SignalB", cancellationToken);
            if (state.SignalMesh is { } mesh && mesh.IsValid() && mesh.GetMaterial(0) is UMaterialInstanceDynamic material)
            {
                material.SetTextureParameterValue("Pattern", _pattern);
            }
        }
        catch (OperationCanceledException)
        {
            // The panel or its module retired while UE was streaming the texture.
        }
        catch (Exception ex)
        {
            view.Status.SetText($"Texture failed   /   {ex.GetType().Name}");
        }
    }

    private void Scan()
    {
        state.Samples++;
        state.Percent = ScanRules.Advance(state.Percent);
        Refresh();
    }

    private void Reset()
    {
        if (view.World is { } world)
        {
            try
            {
                ReplaceTarget(world, new FVector(0.125, 0, 123.75));
            }
            catch (InvalidOperationException)
            {
                view.Status.SetText("Reset failed. Check the target Blueprint.");
                return;
            }
        }
        state.Samples = 0;
        state.Percent = 0;
        Refresh();
    }

    public void Refresh()
    {
        int percent = state.Percent;
        if (view.World is { } world)
        {
            UpdateTarget(world);
        }
        bool complete = percent == 100;
        uint color = complete ? Amber : ScanRules.Color;

        view.ModuleLabel.SetText($"MODULE   /   V{Version}");
        view.Sector.SetText(ScanRules.Sector);
        view.ResetLabel.SetText("Reset");
        view.SwapLabel.SetText(Version == 1 ? "Load V2 patch" : "Restore V1");
        view.Headline.SetText(complete ? "Signal acquired" : ScanRules.Title);
        view.CountLabel.SetText($"{state.Samples:00}");
        view.PercentLabel.SetText($"{percent}%");
        view.Signal.SetPercent(percent / 100f);
        view.Signal.SetFillColorAndOpacity(color);
        view.Sector.SetColorAndOpacity(color);
        view.Scan.SetBackgroundColor(color);
        view.ScanLabel.SetText(complete ? "Scan complete" : $"Scan   +{ScanRules.Gain}%");
        view.Scan.SetIsEnabled(!complete);

        view.Status.SetText(GetStatus(complete));
    }

    private string GetStatus(bool complete)
    {
        if (complete)
        {
            return "Target located. Reset to scan again.";
        }
        if (state.Target is { } actor && state.SignalMesh is { } mesh)
        {
            string path = actor.GetClassPath();
            string blueprint = path[(path.LastIndexOf('/') + 1)..path.LastIndexOf('.')];
            string visibility = mesh.IsVisible() ? "visible" : "hidden";
            return FormattableString.Invariant(
                $"{blueprint}   /   {mesh.GetComponentScale().X:0.0}x   /   Z {mesh.GetComponentLocation().Z:0.00} cm   /   {visibility}");
        }
        return state.Samples == 0 ? "Ready to scan" : $"Tracking signal   /   {state.Percent}%";
    }

    private AActor ReplaceTarget(ActorWorld world, FVector position)
    {
        var next = world.SpawnActor(_targetClass!, position);
        try
        {
            var mesh = FindMesh(next);
            ApplyAppearance(mesh);
            if (state.Target is { } previous && previous.IsValid())
            {
                previous.Destroy();
            }
            state.Target = next;
            state.SignalMesh = mesh;
            state.OriginalMaterial = _baseMaterial;
            return next;
        }
        catch
        {
            if (next.IsValid())
            {
                next.Destroy();
            }
            throw;
        }
    }

    private void UpdateTarget(ActorWorld world)
    {
        var position = new FVector(state.Percent * 10.0 + 0.125, state.Samples * -2.5, 123.75);
        if (state.Target is not { } target || !target.IsValid())
        {
            target = ReplaceTarget(world, position);
        }
        else if (!target.SetActorLocation(position))
        {
            throw new InvalidOperationException("The scan target could not move.");
        }

        if (state.SignalMesh is not { } mesh || !mesh.IsValid())
        {
            mesh = FindMesh(target);
            state.OriginalMaterial = _baseMaterial;
            state.SignalMesh = mesh;
        }
        ApplyAppearance(mesh);
        double scale = ScanRules.MeshScale;
        mesh.SetRelativeTransform(new FTransform(new FVector(0, 0, ScanRules.MeshHeight), FQuat.Identity,
            new FVector(scale, scale, scale)));
        mesh.SetVisibility(state.Samples != 0);
    }

    private static UStaticMeshComponent FindMesh(AActor actor)
    {
        foreach (var mesh in actor.GetComponents<UStaticMeshComponent>())
        {
            if (mesh.GetName() == "SignalMesh")
            {
                return mesh;
            }
        }
        throw new InvalidOperationException("The scan Blueprint needs a static mesh component named SignalMesh.");
    }

    private void ApplyAppearance(UStaticMeshComponent mesh)
    {
        if (!ReferenceEquals(mesh.GetStaticMesh(), _model) && !mesh.SetStaticMesh(_model))
        {
            throw new InvalidOperationException("Could not replace the scan model.");
        }
        var current = mesh.GetMaterial(0);
        if (Version == 1)
        {
            if (!ReferenceEquals(current, _baseMaterial))
            {
                mesh.SetMaterial(0, _baseMaterial);
            }
            return;
        }

        if (current is not UMaterialInstanceDynamic active)
        {
            active = mesh.CreateDynamicMaterialInstance(0, _baseMaterial, "")
                ?? throw new InvalidOperationException("SignalMesh has no material slot 0.");
            if (_pattern != null)
            {
                active.SetTextureParameterValue("Pattern", _pattern);
            }
        }
        active.SetVectorParameterValue("Color", new FLinearColor(0.5f, state.Percent / 100f, 1f));
    }

    public void Dispose()
    {
        _patternLoad?.Cancel();
        _patternLoad?.Dispose();
        _patternLoad = null;
        view.Scan.OnClicked -= Scan;
        view.Reset.OnClicked -= Reset;
    }
}
