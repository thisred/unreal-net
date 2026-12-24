using Orbit.Bindings;
using Orbit.Contracts;
using Finish = PowerShiftManaged.FacilityLayout.Finish;

namespace PowerShiftManaged;

public sealed partial class APowerRules
{
    [UProperty(0f, BlueprintReadWrite = true)] public partial float CircuitPulse { get; set; }
    [UProperty(0f, BlueprintReadWrite = true)] public partial float LockerPulse { get; set; }
    [UProperty(0f, BlueprintReadWrite = true)] public partial float HintTime { get; set; }
    [UProperty(0f, BlueprintReadWrite = true)] public partial float CabinetHint { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int ExitCount { get; set; }

    private static readonly Finish On = new(new(.016f, .92f, .66f), 2.3f);
    private static readonly Finish Off = new(new(.21f, .31f, .36f), .22f);
    private static readonly Finish Amber = new(new(1, .19f, .012f), .67f);
    private static readonly Finish CratePaint = new(new(1, .22f, .018f), 0);
    private static readonly Finish Idle = new(new(.28f, .42f, .48f), .32f);
    private static readonly Finish Live = new(new(.015f, 1, .70f), 2.1f);
    private static readonly Finish Warm = new(new(1, .23f, .015f), 1.1f);
    private LabVisuals? _visuals;

    private void UpdateVisuals(int previous, int next, int prompt, float dt, bool reset, bool seated,
        UStaticMeshComponent crate)
    {
        var view = _visuals;
        bool refresh = reset;
        if (view == null || view.Crate != crate)
        {
            _visuals = view = new LabVisuals(crate, World.Load<UMaterialInterface>("/Game/PowerShift/M_Facility"));
            refresh = true;
        }

        int delta = previous ^ next;
        if (refresh || delta != 0 || view.Seated != seated)
        {
            ReadOnlySpan<int> gates = [AutoDoor, Powered2, Plate, Powered3];
            for (int i = 0; i < gates.Length; i++)
                view.Indicators[i].Show((next & gates[i]) != 0 ? On : Off);
            for (int i = 0; i < view.Caps.Length; i++)
            {
                bool pressed = (next & (i == 0 ? Latch2 : Latch3)) != 0;
                view.Caps[i].SetRelativeLocation(new FVector(pressed ? -8 : -10, 0, 0));
            }
            view.Corners.Show((next & Weighted) != 0 || seated ? On : Amber);
            view.Seated = seated;
            view.Pad.SetRelativeLocation(new FVector(3200, 0, (next & Plate) != 0 ? .85 : 3.8));
        }

        // The second unsuccessful walk off the plate flashes the cabinet and crate twice.
        float previousHint = CabinetHint;
        float remaining = previousHint;
        if (reset) ExitCount = 0;
        else if ((previous & Plate) != 0 && (next & (Plate | Latch3)) == 0 && ++ExitCount == 2)
            remaining = 1.1f;
        remaining = reset || (next & Latch3) != 0 ? 0 : Math.Max(0, remaining - dt);
        if (remaining != previousHint) CabinetHint = remaining;
        bool flash = remaining > .82f || remaining is > .21f and < .54f;
        view.Bulbs[0].Show((next & Latch2) != 0 ? On : Amber);
        view.Bulbs[1].Show((next & Latch3) != 0 ? On : flash ? Amber with { Glow = 4 } : Amber);
        view.Box.Show(flash ? CratePaint with { Glow = 1.4f } : CratePaint);

        float elapsed = HintTime;
        float hint = !reset && prompt == 6 ? elapsed + dt : 0;
        if (hint != elapsed) HintTime = hint;
        bool sweep = hint is > 1 and < 2.1f;
        for (int i = 0; i < view.Cables.Length; i++)
        {
            int signal = i == 0 ? Latch2 : i == 1 ? Latch3 : Plate;
            float pulse = i == 0 ? CircuitPulse : i == 1 ? LockerPulse : 0;
            float fraction = (next & signal) == 0 ? 0 : i == 2 ? 1 : Math.Min(1, pulse + dt * 4);
            if (i == 0 && fraction != pulse) CircuitPulse = fraction;
            if (i == 1 && fraction != pulse) LockerPulse = fraction;
            if (!refresh && (delta & signal) == 0 && (i == 2 || fraction == pulse) &&
                !(i == 0 && (sweep || view.WasSweeping))) continue;

            var run = view.Cables[i];
            for (int k = 0; k < run.Length; k++)
            {
                bool warm = i == 0 && sweep && Math.Abs(k - (2 - hint) * run.Length) <= 2;
                run[k].Show(k < fraction * run.Length ? Live : warm ? Warm : Idle);
            }
        }
        view.WasSweeping = sweep;
    }

    private sealed class Lamp(UMaterialInstanceDynamic material, Finish initial = default)
    {
        internal readonly UMaterialInstanceDynamic Material = material;
        private Finish _shown = initial;

        internal void Show(Finish finish)
        {
            if (_shown == finish) return;
            SetFinish(Material, finish);
            _shown = finish;
        }
    }

    private sealed class LabVisuals
    {
        internal readonly UStaticMeshComponent Crate;
        internal readonly USceneComponent Pad;
        internal readonly USceneComponent[] Caps = new USceneComponent[2];
        internal readonly Lamp[] Bulbs = new Lamp[2];
        internal readonly Lamp[] Indicators = new Lamp[4];
        internal readonly Lamp[][] Cables = new Lamp[3][];
        internal readonly Lamp Corners, Box;
        internal bool Seated, WasSweeping;

        internal LabVisuals(UStaticMeshComponent crate, UMaterialInterface surface)
        {
            Crate = crate;
            var lab = crate.GetOwner() ?? throw new InvalidOperationException("The crate has no lab.");
            const string ready = "PowerShift.Visuals";
            bool reuse = crate.ComponentHasTag(ready);

            T Find<T>(string tag) where T : USceneComponent => lab.FindComponentByTag<T>(tag)
                ?? throw new InvalidOperationException($"Missing lab component {tag}.");

            // The construction palette is shared with scenery. Give each independent signal
            // its own material once. The meshes keep it alive for the next script version.
            Lamp Bind(UStaticMeshComponent mesh, Finish initial) =>
                reuse && mesh.GetMaterial(0) is UMaterialInstanceDynamic existing
                    ? new Lamp(existing) : new Lamp(ApplyFinish(mesh, surface, initial), initial);

            Lamp Group(string tag, Finish initial)
            {
                var parts = lab.GetComponentsByTag<UStaticMeshComponent>(tag);
                if (parts.Length == 0) throw new InvalidOperationException($"Missing lab group {tag}.");
                var lamp = Bind(parts[0], initial);
                for (int i = 1; i < parts.Length; i++) parts[i].SetMaterial(0, lamp.Material);
                return lamp;
            }

            Pad = Find<USceneComponent>("PowerShift.Pad");
            Corners = Group("PowerShift.Corner", Amber);
            Box = Bind(crate, CratePaint);
            for (int i = 0; i < Caps.Length; i++)
            {
                Caps[i] = Find<USceneComponent>($"PowerShift.Cap.{i}");
                Bulbs[i] = Bind(Find<UStaticMeshComponent>($"PowerShift.Bulb.{i}"), Amber);
            }
            for (int i = 0; i < Indicators.Length; i++)
                Indicators[i] = Group($"PowerShift.Indicator.{i}", Off);
            for (int i = 0; i < Cables.Length; i++)
            {
                var run = new List<Lamp>();
                while (lab.FindComponentByTag<UStaticMeshComponent>($"PowerShift.Cable.{i}.{run.Count}") is { } mesh)
                    run.Add(Bind(mesh, Idle));
                if (run.Count == 0) throw new InvalidOperationException($"Missing cable {i}.");
                Cables[i] = run.ToArray();
            }
            if (!reuse) crate.AddComponentTag(ready);
        }
    }
}
