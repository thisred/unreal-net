using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

public sealed partial class APowerRules
{
    // Combat is opt-in. Keep the match on the UE instance across gameplay DLL replacements.
    private const int Engaged = 1, KnockedOut = 2, Cleared = 3;
    private const int MaxIntegrity = 30, TargetCells = 3;
    private const float WarningTime = .70f;
    [UProperty(VisibleInstanceOnly = true)] public partial AActor? Defender { get; set; }
    [UProperty(0, VisibleInstanceOnly = true)] public partial int Encounter { get; set; }
    [UProperty(0, VisibleInstanceOnly = true)] public partial int Integrity { get; set; }
    [UProperty(0, VisibleInstanceOnly = true)] public partial int Cells { get; set; }
    [UProperty(0, VisibleInstanceOnly = true)] public partial int Parried { get; set; }
    [UProperty(0, VisibleInstanceOnly = true)] public partial int Defeats { get; set; }
    [UProperty(0, VisibleInstanceOnly = true)] public partial int ShotsLanded { get; set; }
    [UProperty(0, VisibleInstanceOnly = true)] public partial int SeenScan { get; set; }
    [UProperty(0, VisibleInstanceOnly = true)] public partial int ScanDamage { get; set; }
    [UProperty(0f, VisibleInstanceOnly = true)] public partial float FireDelay { get; set; }
    [UProperty(0f, VisibleInstanceOnly = true)] public partial float WarningLeft { get; set; }
    private bool _locked, _guard;

    internal void BeginEncounter()
    {
        Defender = World.SpawnActor<AShiftSentinel>(new FVector(300, 245, 65));
        Encounter = Engaged;
        Integrity = MaxIntegrity;
        Cells = TargetCells;
        WarningLeft = FireDelay = 0;
        SeenScan = ShotsLanded = Parried = Defeats = 0;
    }

    private bool Fight(float dt, APawn pawn, FVector eye, FRotator aim, bool restart)
    {
        if (Encounter is not (Engaged or KnockedOut)) return false;
        if (Defender is not { } enemy || !enemy.IsValid())
        {
            Encounter = KnockedOut;
            if (restart) BeginEncounter();
            return true;
        }
        if (enemy.GetScript<AShiftSentinel>() is not { } sentinel) return true;
        if (restart)
        {
            Integrity = MaxIntegrity;
            Cells = TargetCells;
            SeenScan = sentinel.ScanCount;
            WarningLeft = FireDelay = 0;
            Encounter = Engaged;
            pawn.GetScript<AShiftPlayer>()?.ResetView(new FVector(120, 0, 2));
        }
        if (Encounter == KnockedOut) return true;
        var target = enemy.GetActorLocation();
        var offset = target - eye;
        var forward = aim.Vector();
        double distance = offset.Size();
        double along = offset.X * forward.X + offset.Y * forward.Y + offset.Z * forward.Z;
        bool visible = distance <= 900 &&
            (!World.LineTraceSingleByChannel(eye, target, out var hit, ignoredActor: pawn) || hit.Actor?.Id == enemy.Id);
        _locked = visible && along > 0 && (offset - forward * along).Size() <= 38;
        _guard = World.GetInputKey("RightMouseButton").IsDown;
        if (SeenScan != sentinel.ScanCount)
        {
            SeenScan = sentinel.ScanCount;
            ScanDamage = sentinel.GetScanPower();
            WarningLeft = WarningTime;
        }
        if (WarningLeft > 0 && (WarningLeft = Math.Max(0, WarningLeft - dt)) == 0 && visible && distance <= 600)
        {
            if (_guard) Parried++;
            else Integrity = Math.Max(0, Integrity - ScanDamage);
            if (Integrity == 0)
            {
                Defeats++;
                Encounter = KnockedOut;
                return true;
            }
        }
        FireDelay = Math.Max(0, FireDelay - dt);
        if (FireDelay == 0 && !_guard && World.GetInputKey("LeftMouseButton").IsDown)
        {
            FireDelay = .30f;
            if (!_locked) return true;
            ShotsLanded++;
            Cells--;
            if (Cells > 0) sentinel.RestartPulse();
            if (Cells == 0)
            {
                Encounter = Cleared;
                Defender = null;
                enemy.Destroy();
                return false;
            }
        }
        return true;
    }
}
