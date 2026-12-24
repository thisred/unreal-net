"""Run via UE's editor Python inside single-player PIE before moving."""
import unreal as u

world = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_game_world()
assert world, "Start single-player PIE"
lab = u.GameplayStatics.get_actor_of_class(world,u.PowerLab)
rules = lab.get_editor_property("logic")
gates = u.GameplayStatics.get_all_actors_of_class(world,lab.get_editor_property("gate_class"))
assert len(gates) == 4
gate = min(gates,key=lambda g:g.get_actor_location().x)
assert rules.get_editor_property("state_flags")==0 and gate.get_actor_location().z==0
checks = []
def step(name, inputs, elapsed, expected):
    result = rules.advance(inputs | (elapsed << 16))
    assert result == expected, (name, result, expected)
    checks.append(name)

# Execute in one script invocation so Tick cannot inject live samples between checks.
step("bypass blocked", 256 | 512, 16, 0)
step("automatic door", 1, 16, 1)
step("exit and re-enter", 0, 16, 1)
step("second room", 256, 16, 128)
step("press twice", 2, 100, 130)
step("second press does not reset timer", 2, 149, 130)
step("latch at 250 ms", 0, 1, 642)
step("third room", 512, 16, 256)
step("grab through closed grille denied", 32, 16, 256)
step("open locker", 4, 250, 1284)
step("player alone cannot finish", 8 | 1024, 16, 1300)
step("plate debounce", 0, 119, 1300)
step("release at 120 ms", 0, 1, 1284)
step("held crate ignored", 16 | 32, 170, 1292)
step("put down", 64, 16, 1284)
step("box not stable yet", 16, 149, 1284)
step("both on pad", 8 | 16, 1, 1332)
step("player leaves", 16, 16, 1332)
step("grab while still standing", 8 | 32, 16, 1308)
step("reset while carrying", 128, 16, 256)
step("reset clears pending timers", 0, 500, 256)
step("locker re-open", 4, 250, 1284)
step("pick up", 32, 16, 1292)
step("lost object cancels grab", 2048, 16, 1284)
step("crate stable", 16, 150, 1332)
step("complete", 16 | 1024, 16, 1396)
step("complete once", 0, 16, 1396)
step("replay", 128, 16, 0)

# Exercise the typed C# frame API through the Blueprint child, including the HUD/action pairing.
if u.SystemLibrary.get_game_name() == "PowerShiftManaged":
    def frame(name, x, expected, *, y=0, z=92, box=(3750, 450, 40), speed=0,
              grounded=True, focus=None, use=False, blocked=False, seated=False, reset=False, ms=16):
        result = rules.advance_frame(ms / 1000, u.Vector(x, y, z), u.Vector(*box), speed, grounded,
                                     focus == "circuit", focus == "locker", focus == "box",
                                     use, blocked, seated, reset)
        assert result == expected, (name, result, expected)
        checks.append(name)

    # Expected tuple is (sample flags, HUD prompt, next state).
    frame("outside sensor", 900, (0, 0, 0), y=201)
    frame("sensor edge", 900, (1, 0, 1), y=-200)
    frame("enter circuit", 1620, (256, 0, 128))
    frame("wrong button", 2300, (256, 6, 128), focus="locker", use=True)
    frame("focus without press", 1920, (256, 1, 128), focus="circuit")
    frame("press and clamp time", 1920, (258, 1, 130), focus="circuit", use=True, ms=500)
    frame("ignore latched button", 1920, (256, 0, 642), focus="circuit", use=True, ms=50)
    frame("enter counterweight", 2920, (768, 0, 256))
    frame("closed locker", 3750, (768, 0, 256), focus="box", use=True)
    frame("airborne", 3200, (768, 0, 256), grounded=False)
    frame("foot at edge", 3300, (776, 0, 272), y=150)
    frame("locker switch", 3600, (772, 1, 260), focus="locker", use=True, ms=200)
    frame("locker powered", 3600, (768, 0, 1284), ms=50)
    frame("grab", 3750, (800, 2, 1292), focus="box", use=True)
    frame("blocked release", 3350, (768, 4, 1292), blocked=True, seated=True, use=True)
    frame("snap to pad", 3350, (832, 5, 1284), seated=True, use=True)
    frame("moving box", 3350, (768, 0, 1284), box=(3200, 0, 40), speed=10, ms=150)
    frame("resting box", 3350, (784, 0, 1332), box=(3200, 0, 40), ms=150)
    frame("finish", 4320, (1808, 0, 1396), box=(3200, 0, 40))
    frame("reset overrides use and loss", 4320, (128, 0, 0), box=(-1, 0, 0), use=True, reset=True)

assert gate.drive(0.6,True,False,False)==1.0
assert abs(gate.get_actor_location().z-268) < .01
assert gate.drive(0.1,False,True,False)==1.0
assert gate.drive(0.1,False,False,False)<1.0
assert gate.drive(0.6,False,True,False)==1.0
assert gate.drive(0.1,False,False,True)==0.0
assert abs(gate.get_actor_location().z) < .01
checks.append("obstruction reopens physical gate")
print("POWER SHIFT PASSED", len(checks), rules.get_class().get_super_class() if hasattr(rules.get_class(),'get_super_class') else rules.get_name())
