using Orbit.Bindings;
using Orbit.Contracts;
using GAS = Orbit.Bindings.Native.GameplayAbilities;
using Tags = Orbit.Bindings.Native.GameplayTags.UBlueprintGameplayTagLibrary;
using AI = Orbit.Bindings.Native.AIModule;
using Engine = Orbit.Bindings.Native.Engine;

namespace PowerShiftManaged;

[UClass]
public sealed partial class UShiftScanAnimation : UAnimInstance
{
    [UProperty(0, VisibleInstanceOnly = true)] public partial int Starts { get; set; }
    [UProperty(0f, VisibleInstanceOnly = true)] public partial float Phase { get; set; }

    [UProperty(0, VisibleInstanceOnly = true)] public partial int Evaluations { get; set; }
    [UProperty(0, VisibleInstanceOnly = true)] public partial int Finishes { get; set; }
    [UProperty(0, VisibleInstanceOnly = true)] public partial int Interruptions { get; set; }

    public override void Override_NativeInitializeAnimation() => Starts++;
    public override void Override_NativePostEvaluateAnimation() => Evaluations++;
    public override void Override_MontageEnded(UObject? montage, bool interrupted)
    {
        if (montage == null) return;
        if (interrupted) Interruptions++;
        else Finishes++;
    }

    public override void Override_NativeUpdateAnimation(float deltaSeconds)
    {
        Phase = (Phase + deltaSeconds * 2f) % MathF.Tau;
    }
}

[UClass]
public sealed partial class UShiftPulseNotify : UAnimNotify
{
    public override bool Override_Received_Notify(AActor? actor, UObject? animation)
    {
        if (animation == null || actor?.GetScript<AShiftSentinel>() is not { } owner) return false;
        owner.PulseCount++;
        return true;
    }
}

[UClass]
public sealed partial class UShiftPulseWindow : UAnimNotifyState
{
    public override bool Override_Received_NotifyBegin(AActor? owner, UObject? animation, float totalDuration)
    {
        if (owner?.GetScript<AShiftSentinel>() is not { } sentinel || animation == null || totalDuration <= 0) return false;
        sentinel.PulseWindow = 1;
        return true;
    }

    public override bool Override_Received_NotifyTick(AActor? owner, UObject? animation, float deltaSeconds)
    {
        if (owner?.GetScript<AShiftSentinel>() is not { } sentinel || deltaSeconds <= 0 || sentinel.PulseWindow <= 0) return false;
        sentinel.PulseWindow++;
        return true;
    }

    public override bool Override_Received_NotifyEnd(AActor? owner, UObject? animation)
    {
        if (owner?.GetScript<AShiftSentinel>() is not { } sentinel || sentinel.PulseWindow < 2) return false;
        sentinel.PulseWindow = -sentinel.PulseWindow;
        return true;
    }
}

[UClass, BehaviorTask(nameof(VisitWaypoint))]
public sealed partial class UShiftPatrolTask : AI.Bases.UBTTaskNode
{
    [UFunction]
    public bool VisitWaypoint(AActor? pawn)
    {
        if (pawn?.GetScript<AShiftSentinel>() is not { } sentinel) return false;
        sentinel.WaypointChecks++;
        return true;
    }
}

[UClass, GameplayAttribute("ScanPower", 10f)]
public sealed partial class UShiftAttributes : GAS.Bases.UAttributeSet { }

[UClass, DelayedServerAbility(.18f)]
public sealed partial class UShiftEchoAbility : GAS.Bases.UGameplayAbility
{
    public override void Override_K2_ActivateAbility() =>
        NativeView.GetAvatarActorFromActorInfo()?.GetScript<AShiftSentinel>()?.EndScanCue();
}

[UClass, TimedGameplayEffect(1.2f), GameplayModifier(typeof(UShiftAttributes), "ScanPower", 7f)]
public sealed partial class UShiftScanEffect : GAS.Bases.UGameplayEffect { }

[UClass, InstantServerAbility]
public sealed partial class UShiftScanAbility : GAS.Bases.UGameplayAbility
{
    public override void Override_K2_ActivateAbility()
    {
        var avatar = NativeView.GetAvatarActorFromActorInfo();
        avatar?.GetScript<AShiftSentinel>()?.EmitScan();
    }
}

[UClass]
[CharacterDefaults(CapsuleRadius = 32, CapsuleHalfHeight = 58, MaxWalkSpeed = 180)]
public sealed partial class AShiftSentinel : ACharacter
{
    [UProperty(0, VisibleInstanceOnly = true)] public partial int PulseWindow { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int PulseCount { get; set; }
    [UProperty(VisibleInstanceOnly = true)] public partial UShiftScanAnimation? Scanner { get; set; }

    [UProperty(0, VisibleInstanceOnly = true)] public partial int PatrolMode { get; set; }

    private static readonly FGameplayTag ScanCue = new("GameplayCue.PowerShift.Scan");
    [UProperty(0, VisibleInstanceOnly = true)] public partial int CompletedEchoes { get; set; }
    [UFunction] public int GetScanPower() => Abilities is { } system
        ? (int)AbilitySystem.GetAttribute<UShiftAttributes>(system, "ScanPower") : 0;

    internal void EndScanCue()
    {
        if (Abilities is { } system && AbilitySystem.RemoveCue(system, ScanCue)) CompletedEchoes++;
    }

    private static readonly FGameplayTag Active = new("PowerShift.Scan.Active");
    private UAbilitySystemComponent? _abilities;
    private UAbilitySystemComponent? Abilities => _abilities ??= PatrolMode == 0
        ? null : GetComponentsByTag<UAbilitySystemComponent>("ShiftAbilities").FirstOrDefault();
    [UProperty(0, VisibleInstanceOnly = true)] public partial int ScanCount { get; set; }
    [UProperty(0, VisibleInstanceOnly = true)] public partial int RecoveredScans { get; set; }
    [UProperty(VisibleInstanceOnly = true)] public partial UObject? RecoveryNode { get; set; }
    private IDisposable? _recovery;
    private float _interval;

    [UFunction]
    public void OnScanReady()
    {
        _recovery?.Dispose();
        _recovery = null;
        RecoveryNode = null;
        RecoveredScans++;
    }

    public override void BeginPlay()
    {
        var mesh = GetMesh();
        mesh.SetSkeletalMeshAsset(World.Load<UObject>("/Game/PowerShift/Combat/SK_Sentinel"));
        mesh.SetCollisionEnabled(ECollisionEnabled.NoCollision);
        mesh.SetRelativeLocation(new FVector(0, 0, HoverHeight));
        if (World.HasLaunchFlag("ShiftCombat")) ResetWindup();
        Scanner = UAnimInstance.Bind<UShiftScanAnimation>(mesh);
        if ((World.HasLaunchFlag("ShiftChallenge") || World.HasLaunchFlag("ShiftCombat")) && HasAuthority())
        {
            StartPatrol();
            var system = AddComponent<UAbilitySystemComponent>();
            if (AbilitySystem.Initialize(system) && AbilitySystem.RegisterAttributes<UShiftAttributes>(system) &&
                system.AddComponentTag("ShiftAbilities"))
            {
                _abilities = system;
                AbilitySystem.SetAttributeBase<UShiftAttributes>(system, "ScanPower", 12f);
            }
        }
    }

    [UFunction]
    public bool TryScan()
    {
        if (Abilities is not { } system || system.GetGameplayTagCount(Active) > 0) return false;
        int before = ScanCount;
        if (!AbilitySystem.TryActivate<UShiftScanAbility>(system) || ScanCount != before + 1) return false;
        var recovery = GAS.UAbilityAsync_WaitGameplayTagRemoved.WaitGameplayTagRemoveFromActor(World, this, Active, true);
        if (recovery != null)
        {
            _recovery?.Dispose();
            RecoveryNode = (UObject)recovery.Target;
            _recovery = recovery.SubscribeRemoved(new(this, nameof(OnScanReady)));
            recovery.ActivateNode();
        }
        // GAS defers a nested GiveAbility until the outer activation releases its ability list lock.
        if (AbilitySystem.AddCue(system, ScanCue) && !AbilitySystem.TryActivate<UShiftEchoAbility>(system))
            AbilitySystem.RemoveCue(system, ScanCue);
        return true;
    }

    internal void EmitScan()
    {
        if (Abilities is not { } system) return;
        var signals = Tags.MakeGameplayTagContainerFromArray(World, [Active, new("PowerShift.Scan.Charged")]);
        if (signals.Count != 2 || !signals.HasTagExact(Active) ||
            !Tags.HasTag(World, signals, new("PowerShift.Scan"), false) || system.AreAbilityTagsBlocked(signals)) return;
        if (!AbilitySystem.ApplyToSelf<UShiftScanEffect>(system, Active)) return;
        ScanCount++;
    }

    [UProperty(0, VisibleInstanceOnly = true)] public partial int PulseStage { get; set; }
    private int _shown;
    private Task? _pulse;
    private CancellationTokenSource? _stopPulse;

    // Restart only the presentation. The server's active GameplayEffect is unaffected.
    [UFunction]
    public void RestartPulse()
    {
        if (ScanCount == 0) return;
        _shown = ScanCount;
        _stopPulse?.Cancel();
        _stopPulse?.Dispose();
        _stopPulse = new CancellationTokenSource();
        _pulse = ShowPulseAsync(_stopPulse.Token);
    }

    [UFunction] public int RetainedAssets() => World.RetainedAssetCount;

    private async Task ShowPulseAsync(CancellationToken cancellation)
    {
        PulseStage = 1;
        var effect = FindComponentByTag<UNiagaraComponent>("ShiftPulse");
        var id = new FPrimaryAssetId("ShiftFX", "DefaultSystem");
        // The component keeps the template after the first pulse. Later restarts can reuse it directly.
        using var lease = effect == null ? await World.AcquirePrimaryAssetAsync<UObject>(id, cancellation) : null;
        if (effect == null)
        {
            Engine.UKismetSystemLibrary.GetPrimaryAssetIdList(World, id.PrimaryAssetType, out var systems);
            if (!systems.Contains(id) || World.GetPrimaryAssetPath(id) == null)
                throw new InvalidOperationException("No registered ShiftFX primary asset.");
            var template = lease!.Asset;
            if (Engine.UKismetSystemLibrary.GetPrimaryAssetIdFromObject(World, template) != id)
                throw new InvalidOperationException("Unexpected primary asset ID.");
            effect = AddComponent<UNiagaraComponent>();
            effect.AddComponentTag("ShiftPulse");
            effect.SetAutoDestroy(false);
            effect.SetAsset(template, true);
        }
        effect.SetVariableFloat("User.Radius", 600f);
        effect.Activate(true);
        PulseStage = 2;
        await Engine.UKismetSystemLibrary.Delay(World, .45f, cancellation);
        if (effect.IsValid()) effect.Deactivate();
        PulseStage = 3;
    }

    [UProperty(0, VisibleInstanceOnly = true)] public partial int WaypointChecks { get; set; }
    [UProperty(0, VisibleInstanceOnly = true)] public partial int DetectionMask { get; set; }
    private float _senseInterval;

    private void StartPatrol()
    {
        if (GetController() == null) SpawnDefaultController();
        if (GetController<AI.AAIControllerProxy>() is not { } controller) return;
        var home = GetActorLocation();
        var turn = home + (World.HasLaunchFlag("ShiftCombat") ? new FVector(80, 255, 0) : new FVector(520, 0, 0));
        var extent = new FVector(60, 60, 140);
        var from = World.TryProjectToNavigation(home, extent, out var start);
        var to = World.TryProjectToNavigation(turn, extent, out var end);
        bool navigate = from && to;
        ConfigurePerception(1500f, 1800f);
        var route = World.CreateMoveSequence<UShiftPatrolTask>(2, .35f, navigate);
        if (!controller.UseBlackboard(route.Blackboard, out var board) || board == null) return;
        board.SetValueAsVector(route.Key(0), navigate ? end : turn);
        board.SetValueAsVector(route.Key(1), navigate ? start : home);
        if (board.GetValueAsVector(route.Key(0)) == (navigate ? end : turn) &&
            controller.RunBehaviorTree(route.Tree))
            PatrolMode = navigate ? 2 : 1;
    }

    public override void Tick(float deltaSeconds)
    {
        if (Abilities is { } system)
        {
            if (_pulse is { IsCompleted: true } finished)
            {
                _pulse = null;
                _stopPulse?.Dispose();
                _stopPulse = null;
                if (!finished.IsCanceled) finished.GetAwaiter().GetResult();
            }
            _senseInterval -= deltaSeconds;
            if (_senseInterval <= 0 && World.GetPlayerPawn(out _) is { } target)
            {
                _senseInterval = .25f;
                if (Sees(target)) DetectionMask |= 1;
                if (Hears(target)) DetectionMask |= 2;
                if ((DetectionMask & 2) == 0) target.ReportNoise();
            }
            _interval -= deltaSeconds;
            if (_interval <= 0 && World.GetPlayerPawn(out _) is { } player &&
                FVector.Dist2D(player.GetActorLocation(), GetActorLocation()) < 600 && TryScan()) _interval = 4;
            // Combat has a dedicated sight beam. Keep the sample Niagara effect for the patrol.
            if (_shown != ScanCount)
            {
                if (World.HasLaunchFlag("ShiftCombat")) _shown = ScanCount;
                else RestartPulse();
            }
        }
        UpdateDrone(deltaSeconds);
    }

    [UFunction]
    public bool PlayPulse(UObject? sequence)
    {
        if (sequence == null || Scanner == null) return false;
        // Binding the current class again must keep the UE instance and its running pose.
        var active = UAnimInstance.Bind<UShiftScanAnimation>(GetMesh());
        if (active != Scanner) return false;
        var anim = active.As<Engine.UAnimInstanceProxy>();
        var montage = sequence.As<Engine.UAnimMontageProxy>();
        return anim.Montage_Play(montage, 1f, Engine.EMontagePlayReturnType.Duration, 0f, true) > 0 &&
            anim.Montage_IsPlaying(montage);
    }
}
