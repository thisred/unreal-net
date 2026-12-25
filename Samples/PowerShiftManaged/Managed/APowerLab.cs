using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

// Preserve BP_Calibration's native parent contract, including its root subobject and Blueprint events.
[UClass]
[ActorDefaults(RootName = "Facility", Tags = new[] { "PowerShift.Lab" }, TickGroup = ScriptTickGroup.PrePhysics)]
public sealed partial class APowerLab : AActor<(bool Ready, bool RequestReset)>
{
    [UProperty(280f, BlueprintReadWrite = true, ClampMin = 150, ClampMax = 450)]
    public partial float Reach { get; set; }

    [UProperty(1f, BlueprintReadWrite = true, ClampMin = 0, ClampMax = 3)]
    public partial float LightScale { get; set; }

    [ActorClassProperty(typeof(APowerRules))]
    public ActorClass? RulesClass { get; private set; }

    [ActorClassProperty(typeof(APowerGate))]
    public ActorClass? GateClass { get; private set; }

    [UProperty(0, VisibleInstanceOnly = true)]
    public partial int Flags { get; set; }

    [UProperty(VisibleInstanceOnly = true)]
    public partial AActor? Logic { get; set; }

    [EditorPreview("Facility", LightScaleProperty = nameof(LightScale))]
    private static ScenePreview Preview() => FacilityLayout.CreatePreview();

    [UFunction(BlueprintImplementableEvent = true)]
    public partial void OnCircuitChanged(int previousState, int currentState);

    [UFunction]
    public void RestartChamber() => State.RequestReset = true;

    public override void BeginPlay()
    {
        Logic = RulesClass == null ? World.SpawnActor<APowerRules>(default) : World.SpawnActor(RulesClass, default);
    }

    public override void Tick(float deltaSeconds)
    {
        // Keep the UE proxy across swaps. The active rules implementation belongs to the current game DLL.
        var rules = Logic?.GetScript<APowerRules>();
        if (rules == null) return;
        if (!State.Ready)
        {
            State.Ready = rules.BuildDevices(LightScale, GateClass) > 0;
            if (State.Ready && World.HasLaunchFlag("ShiftCombat") && HasAuthority()) rules.BeginEncounter();
            else if (State.Ready && World.HasLaunchFlag("ShiftChallenge") && HasAuthority())
                World.SpawnActor<AShiftSentinel>(new FVector(300, 245, 65));
        }
        if (!State.Ready || !rules.TickLab(deltaSeconds, Reach, State.RequestReset))
        {
            ShowUnavailable();
            return;
        }
        State.RequestReset = false;
        int previous = Flags, current = rules.StateFlags;
        if (previous == current) return;
        Flags = current;
        OnCircuitChanged(previous, current);
    }

    private readonly HudCanvas _notice = new();

    private void ShowUnavailable()
    {
        var player = World.GetPlayerController();
        if (player == null || !player.TryGetHudSize(out int width, out int height)) return;
        float x = width * .5f, y = height * .5f;
        var white = new FLinearColor(1, 1, 1);
        _notice.Clear();
        _notice.DrawRect(x - 240, y - 44, 480, 88, new FLinearColor(0, 0, 0, .9f));
        _notice.DrawText("Gameplay connection unavailable", x, y - 14, 18, white, centerX: true, bold: true, centerY: true);
        _notice.DrawText("Check the UnrealBindings log.", x, y + 16, 14, white, centerX: true, centerY: true);
        player.SubmitHud(_notice);
    }
}
