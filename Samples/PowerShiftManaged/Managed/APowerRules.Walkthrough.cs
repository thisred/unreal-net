using System.Globalization;
using Orbit.Bindings;

namespace PowerShiftManaged;

// Opt-in Shipping regression test. Drive the real controller and wait for game state to change.
// Step, elapsed time and input state live in the shared value tuple so a hotfix can resume mid-test.
public sealed partial class APowerRules
{
    private bool? _replay;
    private string? _testDirectory;
    private bool _noShots, _testReload;
    private string? _combatInput;
    private bool _combatVerified;
    private int _combatShots;

    private void Walkthrough(float dt, APawn player, UStaticMeshComponent cube, ref bool requestReset)
    {
        if (!(_replay ??= World.HasLaunchFlag("ShiftTest"))) return;
        if (_testDirectory == null)
        {
            _testDirectory = Path.Combine(World.GetSavedDirectory(), "ShiftTest");
            Directory.CreateDirectory(_testDirectory);
            _noShots = World.HasLaunchFlag("NoShiftShots");
            _testReload = World.HasLaunchFlag("ShiftReloadTest");
        }

        var controller = World.GetPlayerController()!;
        var pos = player.GetActorLocation();
        var eye = player.GetScript<AShiftPlayer>()!.Camera.GetComponentLocation();
        int flags = StateFlags;
        State.Age += dt;
        State.Elapsed += dt;
        bool Has(int mask) => (flags & mask) == mask;
        float Progress(int i) => (_motors ??= Motors)[i]!.GetScript<APowerGate>()!.Progress;

        void Next()
        {
            State.Step++;
            State.Elapsed = 0;
        }

        void Aim(FVector target)
        {
            var d = target - eye;
            double xy = Math.Sqrt(d.X * d.X + d.Y * d.Y);
            controller.SetControlRotation(new FRotator(Math.Atan2(d.Z, xy) * 180 / Math.PI,
                Math.Atan2(d.Y, d.X) * 180 / Math.PI, 0));
        }

        void Travel(double x, double y, FVector target)
        {
            Aim(target);
            var d = new FVector(x - pos.X, y - pos.Y, 0);
            double distance = d.Size();
            if (distance < 10)
            {
                player.GetScript<AShiftPlayer>()!.GetCharacterMovement().StopMovementImmediately();
                Next();
            }
            else player.AddMovementInput(d * (1 / distance), (float)Math.Clamp(distance / 90, .22, 1));
        }

        void Use()
        {
            controller.SendInputKey("E", true);
            State.Using = true;
            Next();
        }

        void Photo(string name, float wait = .55f)
        {
            if (State.Elapsed > wait && (_noShots || World.RequestScreenshot("ShiftTest/" + name))) Next();
        }

        void End(bool pass)
        {
            var result = string.Create(CultureInfo.InvariantCulture,
                $"{(pass ? "PASS" : "FAIL")} step={State.Step} seconds={State.Age:F2} state={flags} player={pos} crate={cube.GetComponentLocation()} sounds={Samples.Count} rules={GetClassPath()}");
            File.WriteAllText(Path.Combine(_testDirectory, "Result.txt"), result);
            _replay = false;
            World.RequestGameExit(pass ? (byte)0 : (byte)2);
        }

        if (State.Step == 0 && Encounter != 0 && !_combatVerified)
        {
            if (State.Elapsed > 24)
            {
                File.WriteAllText(Path.Combine(_testDirectory, "Combat.txt"),
                    $"FAIL stage={Encounter} health={Integrity} cells={Cells} scans={SeenScan} blocks={Parried} deaths={Defeats} hits={ShotsLanded} target={Defender?.GetActorLocation()}");
                End(false);
                return;
            }
            if (Defender?.GetScript<AShiftSentinel>() is { } target) Aim(target.AimPoint);
            if (!_noShots)
            {
                void Capture(int bit, string name)
                {
                    if ((_combatShots & bit) == 0 && World.RequestScreenshot("ShiftTest/" + name)) _combatShots |= bit;
                }
                if (Defeats == 0 && SeenScan == 0 && State.Elapsed > 1) Capture(1, "00-Sentinel");
                else if (Defeats == 0 && WarningLeft is > .3f and < .65f) Capture(2, "00-Charge");
                else if (Encounter == KnockedOut) Capture(4, "00-Knockout");
                else if (_impact is > .3f and < .66f && !_blockedShot) Capture(8, "00-Damage");
                else if (_impact > .35f && _blockedShot) Capture(16, "00-Block");
                else if (_hit > .07f && Cells == 1) Capture(32, "00-Hit");
            }
            // Lose to two unguarded scans, hold reset, block a scan, then aim and fire.
            string? key = Encounter == Cleared ? null : Encounter == KnockedOut ? "R" :
                Defeats == 0 ? null : Parried == 0 ? "RightMouseButton" : "LeftMouseButton";
            if (_combatInput != key)
            {
                if (_combatInput != null) controller.SendInputKey(_combatInput, false);
                _combatInput = key != null && controller.SendInputKey(key, true) ? key : null;
            }
            if (Encounter != Cleared) return;
            _combatVerified = Integrity == MaxIntegrity && Defender == null && Defeats == 1 && Parried >= 1 &&
                ShotsLanded == TargetCells && Cells == 0;
            if (!_combatVerified) { End(false); return; }
            File.WriteAllText(Path.Combine(_testDirectory, "Combat.txt"),
                $"PASS deaths={Defeats} blocks={Parried} hits={ShotsLanded} health={Integrity}");
            controller.SetControlRotation(default);
            State.Elapsed = 0;
        }

        if (State.Using && State.Elapsed > .075f)
        {
            controller.SendInputKey("E", false);
            State.Using = false;
        }
        if (State.Elapsed > (State.Waiting ? 120 : 7))
        {
            if (!_noShots) World.RequestScreenshot("ShiftTest/Failure");
            End(false);
            return;
        }

        switch (State.Step)
        {
            case 0: Photo("01-Arrival", 1.35f); break;
            case 1:
                if (!State.Walking && pos.X <= 183)
                    State.Walking = controller.SendInputKey("W", true);
                if (pos.X > 183)
                {
                    if (State.Walking) controller.SendInputKey("W", false);
                    State.Walking = false;
                    Travel(370, 302, new(545, 300, 155));
                }
                break;
            case 2: Travel(748, 307, new(900, 295, 160)); break;
            case 3: Travel(836, 28, new(1200, 0, 157)); break;
            case 4: Photo("01-Automatic"); break;
            case 5: Travel(1105, 0, new(1510, 0, 153)); break;
            case 6: if (Has(AutoDoor) && Progress(0) > .99f) Next(); break;
            case 7: Travel(1660, 0, new(2480, -102, 119)); break;
            case 8: if (Has(Second)) Photo("02-Circuit"); break;
            case 9: Travel(1920, -234, new(2100, -250, 115)); break;
            case 10: Aim(new(2100, -250, 115)); Photo("02-Switch"); break;
            case 11: Use(); break;
            case 12:
                if (Has(Latch2))
                {
                    requestReset = true;
                    Next();
                }
                break;
            case 13: if (flags == Second && State.Elapsed > .45f) Next(); break;
            case 14: Travel(1920, -234, new(2100, -250, 115)); break;
            case 15: if (State.Elapsed > .2f) Use(); break;
            case 16: if (Has(Powered2) && Progress(1) >= 1) Next(); break;
            case 17: Travel(1950, 0, new(2500, -80, 118)); break;
            case 18: Photo("02-Activated"); break;
            case 19: Travel(2960, 0, new(4120, 34, 97)); break;
            case 20: if (Has(Third)) Photo("03-Arrival"); break;
            case 21: Travel(3200, 0, new(4200, 92, 59)); break;
            case 22: if (Has(Plate) && Progress(2) >= 1) Photo("03-Standing"); break;
            case 23: Travel(3480, 0, new(4200, 30, 144)); break;
            case 24: if (!Has(Plate) && Progress(2) == 0) Next(); break;
            case 25: Travel(3600, 110, new(3600, 285, 115)); break;
            case 26: Aim(new(3600, 285, 115)); Photo("03-Locker"); break;
            case 27: Use(); break;
            case 28: if (Has(Powered3) && Progress(3) >= 1) Next(); break;
            case 29: Travel(3750, 212, new(3750, 450, 42)); break;
            case 30: Aim(cube.GetComponentLocation()); Photo("03-Weight"); break;
            case 31: Use(); break;
            case 32: if (Has(Carrying) && State.Elapsed > .5f) Next(); break;
            case 33: Travel(3750, 0, new(3750, 405, 140)); break;
            case 34: Aim(new(3200, 0, 134)); if (State.Elapsed > .7f) Next(); break;
            case 35: Travel(3350, 0, new(3200, 0, 105)); break;
            case 36:
                Aim(new(3200, 0, 117));
                if (State.Seated && !State.Blocked && !Has(Plate)) Photo("03-Carry", .95f);
                break;
            case 37: Use(); break;
            case 38:
                if (!Has(Weighted | Plate)) break;
                Aim(new(3200, 0, 45));
                if (_testReload && State.Elapsed > .85f)
                {
                    var token = Environment.ProcessId.ToString(CultureInfo.InvariantCulture);
                    if (!State.Waiting)
                    {
                        File.WriteAllText(Path.Combine(_testDirectory, "Seated.txt"), token);
                        State.Waiting = true;
                    }
                    string resume = Path.Combine(_testDirectory, "Resume.txt");
                    if (!File.Exists(resume) || File.ReadAllText(resume).Trim() != token) break;
                    State.Waiting = false;
                }
                Photo("03-Seated", 1.1f);
                break;
            case 39: Travel(3720, 0, new(4200, 0, 150)); break;
            case 40: if (Has(Weighted) && Progress(2) == 1) Photo("03-Powered"); break;
            case 41:
                if (Has(Finished))
                {
                    // The second room was reset in step 12. It must still count toward the run time.
                    if (State.RunSeconds + dt + .1f < State.Age) End(false);
                    else Next();
                }
                else Travel(4370, 0, new(4600, 0, 165));
                break;
            case 42: if (Has(Finished)) Photo("04-Complete", .95f); break;
            case 43: if (State.Elapsed > .6f) { controller.SendInputKey("R", true); Next(); } break;
            case 44:
                if (State.Elapsed > 1.4f)
                {
                    controller.SendInputKey("R", false);
                    End(flags == 0 && State.RunSeconds <= State.Elapsed && pos.X < 150 && Samples.Count == 8 &&
                        Samples.Values.All(clip => clip is USoundBase && clip.IsValid()));
                }
                break;
        }
    }
}
