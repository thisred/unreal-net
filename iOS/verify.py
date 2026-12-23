#!/usr/bin/env python3
"""Validate the native iOS probe in a new simulator session. No developer identity needed."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import time
import uuid


ROOT = Path(__file__).resolve().parents[1]
BUNDLE = "com.projecta.orbitprobe"
RID = "iossimulator-arm64"


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def sim(*args, **kwargs):
    return subprocess.check_output(["xcrun", "simctl", *args], text=True, timeout=150, **kwargs).strip()


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def inventory(app):
    return {str(p.relative_to(app)): sha(p) for p in sorted(app.rglob("*")) if p.is_file()}


def check_il(path):
    # ECMA-335 II.25.3.3, inspect the CLI header at PE data directory index 14.
    data = path.read_bytes()

    def u32(offset):
        return struct.unpack_from("<I", data, offset)[0]

    pe = u32(0x3C)
    optional = pe + 24
    sections = optional + struct.unpack_from("<H", data, pe + 20)[0]
    directories = optional + (96 if data[optional:optional + 2] == b"\x0b\x01" else 112)
    rva = u32(directories + 14 * 8)
    for i in range(struct.unpack_from("<H", data, pe + 6)[0]):
        section = sections + i * 40
        delta = rva - u32(section + 12)
        if 0 <= delta < u32(section + 16):
            header = u32(section + 20) + delta
            require(u32(header + 16) & 1 and not u32(header + 68), f"Expected IL only in {path}")
            return sha(path)
    raise RuntimeError(f"No CLI header for {path}")


def publish(path, data):
    temporary = path.with_suffix(".tmp")
    temporary.write_bytes(data)
    temporary.replace(path)


def verify(device, run, report, external_patch):
    subprocess.run(["bash", "iOS/build-probe.sh", RID, "--v1-only"], check=True)
    app = ROOT / "out/apple" / RID / "OrbitProbe.app"
    sim("bootstatus", device, "-b")
    sim("install", device, app)
    bundle = Path(sim("get_app_container", device, BUNDLE, "app"))
    probe = Path(sim("get_app_container", device, BUNDLE, "data")) / "Documents" / run
    require(not probe.exists(), "Evidence directory already exists")
    before = inventory(bundle)
    require(not (bundle / "Managed/Patch").exists(), "A patch was already bundled")
    v1 = check_il(bundle / "Managed/Orbit.Game.dll")
    launch = sim("launch", "--terminate-running-process", "--stderr=" + str(report / "stderr.log"),
                 device, BUNDLE, env=dict(os.environ, SIMCTL_CHILD_ORBIT_AUTOTEST=run))
    pid = int(launch.split(":")[-1])
    frames = []

    def check(action, version, percent, count, screenshot=None, rejected=False):
        index = len(frames)
        if index:
            publish(probe / f"{index}.go", action.encode())
        message = probe / f"{index}.json"
        deadline = time.monotonic() + 25
        while not message.exists():
            if (probe / "error.txt").exists():
                raise RuntimeError((probe / "error.txt").read_text())
            require(time.monotonic() < deadline, f"Timeout for {action}, see {report}/stderr.log")
            time.sleep(.08)
        require(not (probe / "error.txt").exists(), f"Dispatch failed at {index}")
        frame = json.loads(message.read_text())
        expected = {
            "pid": pid, "action": action, "ModuleLabel": f"MODULE   /   V{version}",
            "CountLabel": f"{count:02d}", "PercentLabel": f"{percent}%", "Scan": percent < 100,
            "SwapLabel": "Load V2 patch" if version == 1 else "Restore V1",
            "ScanLabel": "Scan complete" if percent == 100 else ("Scan   +12%" if version == 1 else "Scan   +25%"),
            "Headline": "Signal acquired" if percent == 100 else ("Deep space scan" if version == 1 else "Pulsar sweep"),
            "Sector": "SECTOR  01   /   CYGNUS" if version == 1 else "SECTOR  02   /   LYRA",
            "Status": ("Patch rejected   /   BadImageFormatException" if rejected else
                       "Target located. Reset to scan again." if percent == 100 else
                       f"Tracking signal   /   {percent}%" if count else "Ready to scan"),
        }
        for key, value in expected.items():
            require(frame[key] == value, f"Expected {key}={value} at {index}, got {frame}")
        require(abs(frame["Signal"] * 100 - percent) < .001, f"Progress mismatch {frame}")
        frames.append(frame)
        shutil.copy(message, report)
        print(index, action, frame["ModuleLabel"], frame["PercentLabel"], frame["Status"], flush=True)
        if screenshot:
            time.sleep(.42)
            sim("io", device, "screenshot", report / (screenshot + ".png"))

    check("Launch", 1, 0, 0)
    runtime = dict(line.split("=", 1) for line in (probe / "runtime.txt").read_text().splitlines())
    require(runtime["rid"] == RID and int(runtime["pid"]) == pid and runtime["framework"].startswith(".NET 11.")
            and runtime["compiled"] == "False" and runtime["supported"] == "True", runtime)
    shutil.copy(probe / "runtime.txt", report)
    check("Scan", 1, 12, 1)
    patch = probe / "Patch/Orbit.Game.dll"
    patch.parent.mkdir()
    publish(patch, b"invalid CLI image")
    check("Swap", 1, 12, 1, rejected=True)
    check("Scan", 1, 24, 2, "V1")
    source = external_patch
    if not source:
        build = report.parent / ("v2-" + run)
        subprocess.run(["dotnet", "build", "Managed/Game/Orbit.Game.csproj", "-c", "Release",
                        "-p:PatchVersion=2", "--artifacts-path", build], check=True)
        source = build / "bin/Orbit.Game/release/Orbit.Game.dll"
    publish(patch, source.read_bytes())
    v2 = check_il(patch)
    require(v1 != v2, "V2 matches V1")
    check("Swap", 2, 24, 2, "V2-preserved")
    check("Scan", 2, 49, 3, "V2")
    check("Swap", 1, 49, 3)
    check("Scan", 1, 61, 4)
    check("Swap", 2, 61, 4)
    check("Scan", 2, 86, 5)
    check("Swap", 1, 86, 5)
    check("Scan", 1, 98, 6)
    check("Scan", 1, 100, 7, "Complete")
    check("Reset", 1, 0, 0)
    unloads = (probe / "unloads.csv").read_text().splitlines()
    require(unloads == ["1,1", "2,2", "3,3", "4,4"], f"Unload failure {unloads}")
    require(before == inventory(bundle), "Installed app contents changed")
    shutil.copy(probe / "unloads.csv", report)
    info = {"passed": True, "device": device, "run": run, "runtime": runtime,
            "host": "UIKit / OrbitAppleRuntime", "v1IL": v1, "v2IL": v2,
            "v2Origin": "supplied" if external_patch else "built-after-launch",
            "v2Bundled": False, "unloads": unloads, "unchangedFiles": len(before), "frames": frames}
    (report / "results.json").write_text(json.dumps(info, indent=2) + "\n")
    (report / "bundle.json").write_text(json.dumps(before, indent=2) + "\n")
    (report.parent / "LastRun.path").write_text(str(report) + "\n")
    print(f"PASS pid {pid}, 4 swaps, 4 collected, {len(before)} stable files. {report}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("udid", help="iPhone simulator UDID")
    parser.add_argument("--patch", type=Path, help="Use a trusted Orbit.Game.dll V2, e.g. from Win64 Shipping")
    args = parser.parse_args()
    patch_path = args.patch.resolve(strict=True) if args.patch else None
    os.chdir(ROOT)
    os.environ["PATH"] = str(Path.home() / ".dotnet") + ":" + os.environ["PATH"]
    session = str(uuid.uuid4())
    output = ROOT / "out/apple" / ("Test-" + session)
    output.mkdir(parents=True)
    verify(args.udid, session, output, patch_path)
