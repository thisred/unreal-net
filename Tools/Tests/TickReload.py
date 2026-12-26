"""Observe the same UE components during a rejected, applied and restored DLL."""
import os
from pathlib import Path
import time
import traceback
import uuid

import unreal as ue

root = Path(os.environ["UNREALNET_TICK_PROOF"]).resolve()
project = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir())).resolve()
if project != root / "CropoutManaged" or not root.name.startswith("TickReload-"):
    raise RuntimeError("Expected the isolated Test-TickReload.ps1 fixture")
patch = project / "Binaries/UnrealNet/Win64/Managed/Patch"
pid = os.getpid()


def log(text):
    ue.log("TICK_PROBE " + text)


def flags(deposit):
    world = ue.find_object(None, "/Game/Village.Village")
    gm = ue.GameplayStatics.get_game_mode(world)
    pawn = ue.GameplayStatics.get_player_pawn(world, 0)
    return tuple(a.get_components_by_class(ue.OrbitScriptComponent)[0].is_component_tick_enabled()
                 for a in (gm, pawn)) + (deposit.is_component_tick_enabled(),)


def verify(deposit, label, expected):
    state = flags(deposit)
    log(f"{label} GameMode={state[0]} Player={state[1]} Deposit={state[2]}")
    if state != expected or (root / "unexpected-retry").exists():
        raise RuntimeError(f"Expected Tick flags {expected} without a retry")


def reload_game(version, rejected=False):
    if (patch / "session.txt").read_text() != str(pid):
        raise RuntimeError("Unexpected patch session")
    nonce = uuid.uuid4().hex
    pending = patch / f"{nonce}.tmp"
    pending.write_text(f"{pid} {nonce} {version}")
    pending.replace(patch / "request.txt")
    answer = patch / f"{nonce}.result"
    while not answer.exists():
        yield
    lines = answer.read_text().splitlines()
    expected = ["error tick-probe-rejection"] if rejected else [f"ok {pid} {version}", "unloaded"]
    if lines != expected:
        raise RuntimeError(f"Expected {expected}, got {lines}")


def run():
    while not all((root / tag).exists() for tag in ["mode-failed", "player-start"]):
        yield
    world = ue.find_object(None, "/Game/Village.Village")
    deposit = None
    while not deposit:
        yield
        deposit = next((c for a in ue.GameplayStatics.get_all_actors_of_class(world, ue.CropInteractable)
                        for c in a.get_components_by_class(ue.CropDepositComponent)), None)
    verify(deposit, "initial V1", (False, False, False))
    reject = root / "reject"
    reject.touch()
    yield from reload_game(2, rejected=True)
    for _ in range(4):
        yield
    verify(deposit, "rejected V2", (False, False, False))
    reject.unlink()
    yield from reload_game(2)
    verify(deposit, "fixed V2", (True, True, True))
    while not all((root / tag).exists() for tag in ["mode-fixed", "player-fixed", "deposit-fixed"]):
        yield
    yield from reload_game(1)
    verify(deposit, "restored V1", (True, False, False))
    while not all((root / tag).exists() for tag in ["mode-restored", "player-restored"]):
        yield
    for actor, initial in [("mode", "failed"), ("player", "start")]:
        ids = {(root / f"{actor}-{stage}").read_text() for stage in (initial, "fixed", "restored")}
        if len(ids) != 1:
            raise RuntimeError(f"Actor changed during reload: {ids}")
    log("PASS same actors, failed patch stayed paused, both DLLs unloaded")


steps = run()
deadline = time.monotonic() + 30


def advance(_dt):
    try:
        if time.monotonic() > deadline:
            raise TimeoutError("Tick markers or patch response missing")
        next(steps)
        return True
    except StopIteration:
        pass
    except Exception:
        log("FAIL " + traceback.format_exc())
    ue.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


ue.register_ticker_callback(advance, 0.05)
ue.EditorPythonScripting.set_keep_python_script_alive(True)
