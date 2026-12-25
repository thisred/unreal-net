using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

public sealed partial class APowerRules
{
    // Combat is opt-in. Keep the match on the UE instance across gameplay DLL replacements.
    private const int Engaged = 1, KnockedOut = 2, Cleared = 3;
    private const int MaxIntegrity = 30, TargetCells = 3;
    private const float WarningTime = 1.35f;
    private const float FeedbackTime = .74f;
    private float _impact, _fire, _hit, _victory;
    private bool _blockedShot, _inSight, _inRange;
    private float _distance;
    private int _lostHp;
    private FVector _dronePoint;
    private readonly Dictionary<string, USoundBase> _combatSounds = [];

    private USoundBase CombatClip(string name)
    {
        if (!_combatSounds.TryGetValue(name, out var audio) || !audio.IsValid())
            _combatSounds[name] = audio = World.Load<USoundBase>("/Game/PowerShift/Combat/" + name);
        return audio;
    }

    private void Cue(string name) => World.PlaySound2D(CombatClip(name), .76f, owner: this);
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
        foreach (var clip in new[] { "Charge", "Impact", "Deflect", "Discharge", "Rupture" }) CombatClip(clip);
        _impact = _fire = _hit = _victory = 0;
        Defender = World.SpawnActor<AShiftSentinel>(new FVector(445, -105, 65));
        Encounter = Engaged;
        Integrity = MaxIntegrity;
        Cells = TargetCells;
        WarningLeft = FireDelay = 0;
        SeenScan = ShotsLanded = Parried = Defeats = 0;
    }

    private bool Fight(float dt, APawn pawn, FVector eye, FRotator aim, bool restart)
    {
        _impact = Math.Max(0, _impact - dt);
        _fire = Math.Max(0, _fire - dt);
        _hit = Math.Max(0, _hit - dt);
        _victory = Math.Max(0, _victory - dt);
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
            sentinel.ResetWindup();
            _impact = _fire = _hit = 0;
            WarningLeft = FireDelay = 0;
            Encounter = Engaged;
            pawn.GetScript<AShiftPlayer>()?.ResetView(new FVector(120, 0, 2));
        }
        if (Encounter == KnockedOut) return true;
        var target = _dronePoint = sentinel.AimPoint;
        var offset = target - eye;
        var forward = aim.Vector();
        double distance = offset.Size();
        _distance = (float)distance;
        double along = offset.X * forward.X + offset.Y * forward.Y + offset.Z * forward.Z;
        bool visible = distance <= 900 &&
            (!World.LineTraceSingleByChannel(eye, target, out var hit, ignoredActor: pawn) || hit.Actor?.Id == enemy.Id);
        _inSight = visible;
        _inRange = visible && distance <= 600;
        var miss = offset - forward * along;
        _locked = visible && along > 0 && Math.Abs(miss.Z) < 32 && miss.Size() <= 63;
        _guard = World.GetInputKey("RightMouseButton").IsDown;
        if (SeenScan != sentinel.ScanCount)
        {
            SeenScan = sentinel.ScanCount;
            ScanDamage = sentinel.GetScanPower();
            WarningLeft = WarningTime;
            if (_inRange) Cue("Charge");
        }
        bool winding = WarningLeft > 0;
        WarningLeft = Math.Max(0, WarningLeft - dt);
        sentinel.FocusScan(_inRange && WarningLeft > 0 ? 1 - WarningLeft / WarningTime : 0);
        if (winding && WarningLeft == 0 && _inRange)
        {
            sentinel.PulseFlash();
            _impact = FeedbackTime;
            _blockedShot = _guard;
            _lostHp = _guard ? 0 : Math.Min(Integrity, ScanDamage);
            if (_guard) Parried++;
            else Integrity -= _lostHp;
            Cue(_guard ? "Deflect" : "Impact");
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
            _fire = .13f;
            Cue("Discharge");
            if (!_locked) return true;
            _hit = .22f;
            sentinel.Flinch();
            ShotsLanded++;
            Cells--;
            if (Cells == 0)
            {
                Encounter = Cleared;
                _victory = 1.7f;
                Cue("Rupture");
                Defender = null;
                enemy.Destroy();
                return false;
            }
        }
        return true;
    }
}
