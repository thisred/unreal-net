using Orbit.Bindings;
using Orbit.Contracts;

namespace PowerShiftManaged;

// UpdateLab samples the world through the SDK. This actor owns progression,
// latches, grabs and timers. Keeping them on the UE instance preserves a live puzzle on reload.
[UClass]
public sealed partial class APowerRules : AActor<(int Step, float Age, float Elapsed, bool Using,
    bool Walking, bool Waiting, bool Seated, bool Blocked, float ResetTime, float RunSeconds)>
{
    [UProperty(0, BlueprintReadWrite = true)] public partial int StateFlags { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int StableMs { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int ReleaseMs { get; set; }
    [UProperty(0, BlueprintReadWrite = true)] public partial int DelayMs { get; set; }

    private const int Sense = 1, Button2 = 2, Button3 = 4, Foot = 8, Resting = 16,
        Grab = 32, LetGo = 64, Reset = 128, Enter2 = 256, Enter3 = 512, Exit = 1024, Lost = 2048;
    private const int AutoDoor = 1, Latch2 = 2, Latch3 = 4, Carrying = 8, Plate = 16,
        Weighted = 32, Finished = 64, Second = 128, Third = 256, Powered2 = 512, Powered3 = 1024;

    // Keep the packed entry point for existing Blueprints and the cross-edition PIE tests.
    [UFunction]
    public int Advance(int inputs) => Step(StateFlags, inputs & 0xffff, inputs >> 16);

    // Also exposed for deterministic Blueprint tests without moving the player or the box.
    [UFunction]
    public bool AdvanceFrame(float deltaSeconds, FVector player, FVector crate, float crateSpeed,
        bool grounded, bool circuitButton, bool lockerButton, bool aimedAtCrate,
        bool use, bool blocked, bool seated, bool restart,
        out int inputs, out int prompt, out int nextState)
    {
        int previous = StateFlags;
        inputs = restart ? Reset : Contacts(player, crate, grounded, crateSpeed);
        prompt = restart ? 0 : Interaction(previous, player, circuitButton, lockerButton,
            aimedAtCrate, use, blocked, seated, ref inputs);
        int elapsed = Math.Clamp((int)MathF.Floor(deltaSeconds * 1000f + .5f), 1, 200);
        nextState = Step(previous, inputs, elapsed);
        return true;
    }

    private static int Contacts(FVector player, FVector crate, bool grounded, float crateSpeed)
    {
        static bool OnPad(FVector p) => Math.Abs(p.X - 3200) <= 100 && Math.Abs(p.Y) <= 150;

        int inputs = 0;
        if (player.X is >= 900 and <= 1200 && Math.Abs(player.Y) <= 200) inputs |= Sense;
        if (player.X >= 1620) inputs |= Enter2;
        if (player.X >= 2920) inputs |= Enter3;
        if (player.X >= 4320) inputs |= Exit;
        if (OnPad(player) && grounded && player.Z < 105) inputs |= Foot;
        if (OnPad(crate) && crate.Z is > 37 and < 42.5 && crateSpeed < 10) inputs |= Resting;
        if (crate.Z is < -200 or > 510 || crate.X is < 0 or > 4600 || Math.Abs(crate.Y) > 625)
            inputs |= Lost;
        return inputs;
    }

    // A prompt and its action must always use the same hit and pre-step state.
    private static int Interaction(int state, FVector player, bool circuitButton, bool lockerButton,
        bool aimedAtCrate, bool use, bool blocked, bool seated, ref int inputs)
    {
        if ((state & Finished) != 0) return 0;
        if ((state & Carrying) != 0)
        {
            if (use && !blocked) inputs |= LetGo;
            return blocked ? 4 : seated ? 5 : 3;
        }
        bool needsCircuit = (state & (Second | Latch2)) == Second;
        bool needsLocker = (state & (Third | Latch3)) == Third;
        if ((circuitButton && needsCircuit) || (lockerButton && needsLocker))
        {
            if (use) inputs |= circuitButton ? Button2 : Button3;
            return 1;
        }
        if (aimedAtCrate && (state & Powered3) != 0)
        {
            if (use) inputs |= Grab;
            return 2;
        }
        if (Math.Abs(player.Y) < 200)
        {
            if (needsCircuit && player.X > 2290) return 6;
            if ((state & (Third | Plate)) == Third && player.X > 3990) return 7;
        }
        return 0;
    }

    private int Step(int previous, int inputs, int dt)
    {
        int s = previous;
        bool Has(int signal) => (inputs & signal) != 0;
        if (Has(Reset))
        {
            StableMs = ReleaseMs = DelayMs = 0;
            return StateFlags = (s & Finished) != 0 ? 0 : s & (Second | Third);
        }
        if ((s & Finished) != 0) return s;
        if ((s & (Second | Third)) == 0)
        {
            if (Has(Sense)) s |= AutoDoor;
            if (Has(Enter2) && (s & AutoDoor) != 0) s = Second;
        }
        else if ((s & Second) != 0)
        {
            if (Has(Button2)) s |= Latch2;
            if ((s & (Latch2 | Powered2)) == Latch2)
            {
                int delay = Math.Min(250, DelayMs + dt);
                DelayMs = delay;
                if (delay >= 250) s |= Powered2;
            }
            if (Has(Enter3) && (s & Powered2) != 0)
            {
                s = Third;
                DelayMs = 0;
            }
        }
        else
        {
            if (Has(Button3)) s |= Latch3;
            if ((s & (Latch3 | Powered3)) == Latch3)
            {
                int delay = Math.Min(250, DelayMs + dt);
                DelayMs = delay;
                if (delay >= 250) s |= Powered3;
            }
            if (Has(Grab) && (s & Powered3) != 0) s |= Carrying;
            if (Has(LetGo | Lost)) s &= ~Carrying;
            int lastStable = StableMs;
            int stable = Has(Resting) && !Has(Lost) && (s & Carrying) == 0
                ? Math.Min(150, lastStable + dt) : 0;
            if (lastStable != stable) StableMs = stable;
            s = stable >= 150 ? s | Weighted : s & ~Weighted;
            if (Has(Foot) || (s & Weighted) != 0)
            {
                s |= Plate;
                if (ReleaseMs != 0) ReleaseMs = 0;
            }
            else if ((s & Plate) != 0)
            {
#if GAME_PATCH
                const int releaseDelay = 200;
#else
                const int releaseDelay = 120;
#endif
                if ((ReleaseMs += dt) >= releaseDelay) s &= ~Plate;
            }
            if (Has(Exit) && (s & Weighted) != 0) s |= Finished;
        }
        if (previous != s) StateFlags = s;
        return s;
    }
}
