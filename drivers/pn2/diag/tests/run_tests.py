#!/usr/bin/env python3
import json
import os
import select
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
DIAG = ROOT / "drivers" / "pn2" / "diag"
BUILD = DIAG / "tests" / "build"
FIXTURES = DIAG / "fixtures"
CTRL = ROOT / "applications" / "vrhome" / "src" / "input"

checks = 0
failures = 0


def check(ok, label, detail=""):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print(f"FAIL {label}")
        if detail:
            print(detail)


def run(cmd, **kwargs):
    return subprocess.run(cmd, text=True, capture_output=True, **kwargs)


def compiler():
    if os.environ.get("CC"):
        return os.environ["CC"]
    for name in ("cc", "gcc", "clang"):
        path = shutil.which(name)
        if path:
            return path
    return None


def main():
    BUILD.mkdir(parents=True, exist_ok=True)
    cc = compiler()
    check(cc is not None, "host compiler found")
    if cc is None:
        print("0/20 checks passed")
        return 1

    unit = BUILD / "test_ctrl_state"
    diag = BUILD / "pn2_ctrl_diag"
    unit.unlink(missing_ok=True)
    diag.unlink(missing_ok=True)
    base_flags = ["-std=c99", "-O0", "-g", "-Wall", "-Wextra", "-Werror", f"-I{CTRL}"]

    unit_build = run([cc, *base_flags, "-DCTRL_STATE_HOST_TEST",
                      str(DIAG / "tests" / "test_ctrl_state.c"),
                      str(CTRL / "ctrl_state.c"), "-o", str(unit)])
    check(unit_build.returncode == 0, "pure decoder compile", unit_build.stderr)

    unit_run = run([str(unit)]) if unit.exists() else None
    check(unit_run is not None and unit_run.returncode == 0 and
          "95 checks, 0 failure(s)" in unit_run.stdout,
          "pure decoder tests", unit_run.stdout + unit_run.stderr if unit_run else "")

    calib = BUILD / "test_pn2_calib"
    calib.unlink(missing_ok=True)
    calib_build = run([cc, *base_flags,
                       f"-I{ROOT / 'drivers' / 'pn2' / 'monado'}",
                       str(DIAG / "tests" / "test_pn2_calib.c"),
                       str(ROOT / "drivers" / "pn2" / "monado" / "pn2_calib.c"),
                       "-lm", "-o", str(calib)])
    check(calib_build.returncode == 0, "calibration parser compile", calib_build.stderr)
    calib_run = run([str(calib)]) if calib.exists() else None
    check(calib_run is not None and calib_run.returncode == 0 and
          "0 failure(s)" in calib_run.stdout,
          "calibration parser tests", calib_run.stdout + calib_run.stderr if calib_run else "")
    real_run = run([str(calib), str(ROOT / "system" / "persist_calib" / "camera" / "device_calibration.xml")]) if calib.exists() else None
    check(real_run is not None and real_run.returncode == 0 and
          "0 failure(s)" in real_run.stdout,
          "factory calibration parse", real_run.stdout + real_run.stderr if real_run else "")

    diag_build = run([cc, *base_flags, str(DIAG / "pn2_ctrl_diag.c"),
                      str(CTRL / "ctrl_state.c"), "-o", str(diag),
                      "-pthread", "-lm"])
    check(diag_build.returncode == 0, "diagnostic compile", diag_build.stderr)

    fixture_build = run([sys.executable, str(DIAG / "tests" / "gen_fixtures.py"),
                         "--out", str(FIXTURES)])
    fixture_names = {"complete.bin", "partial.bin", "midwrite.bin", "empty.bin", "sentinel.bin"}
    check(fixture_build.returncode == 0 and
          {p.name for p in FIXTURES.glob("*.bin")} == fixture_names,
          "fixture generation", fixture_build.stderr)
    if not diag.exists():
        print(f"{checks - failures}/{checks} checks failed before CLI build")
        return 1

    def cli(*args):
        return run([str(diag), *args])

    complete = FIXTURES / "complete.bin"
    partial = FIXTURES / "partial.bin"
    midwrite = FIXTURES / "midwrite.bin"
    empty = FIXTURES / "empty.bin"
    sentinel = FIXTURES / "sentinel.bin"

    result = cli("--help")
    check(result.returncode == 0 and "--path" in result.stdout, "help contract")

    result = cli("--version")
    check(result.returncode == 0 and result.stdout.strip() == "pn2-ctrl-diag 1", "version contract")

    result = cli("--file", str(complete), "--json")
    payload = json.loads(result.stdout) if result.stdout else {}
    check(result.returncode == 0 and payload.get("schema") == "pn2-ctrl-diag/1" and
          len(payload.get("slots", [])) == 2,
          "complete fixture json", result.stderr)

    result = cli("--file", str(complete))
    check(result.returncode == 0 and "left: complete" in result.stdout and
          "right: complete" in result.stdout,
          "complete fixture text", result.stderr)

    result = cli("--file", str(complete), "--json")
    payload = json.loads(result.stdout) if result.stdout else {}
    slots = payload.get("slots", [])
    check(result.returncode == 0 and len(slots) == 2 and
          slots[0].get("keys", {}).get("battery") == 81 and
          slots[1].get("keys", {}).get("battery") == 82,
          "decoded key fields", result.stderr)

    result = cli("--file", str(partial))
    check(result.returncode == 0, "partial fixture status", result.stderr)

    result = cli("--file", str(midwrite))
    check(result.returncode == 3, "mid-write fixture status", result.stderr)

    result = cli("--file", str(empty))
    check(result.returncode == 2, "empty fixture status", result.stderr)

    result = cli("--file", str(sentinel), "--json")
    payload = json.loads(result.stdout) if result.stdout else {}
    slots = payload.get("slots", [])
    check(result.returncode == 0 and slots and
          all(slot.get("fused", {}).get("status") == 0 for slot in slots),
          "sentinel fixture status", result.stderr)

    result = cli("--file", str(FIXTURES / "missing.bin"))
    check(result.returncode == 1, "missing capture status")

    short = BUILD / "short.bin"
    short.write_bytes(b"\0" * 100)
    long = BUILD / "long.bin"
    long.write_bytes(b"\0" * 1025)
    short_result = cli("--file", str(short))
    long_result = cli("--file", str(long))
    check(short_result.returncode == 1 and long_result.returncode == 1,
          "invalid capture size status")

    result = cli("--file", str(complete), "--slot", "middle")
    conflict = cli("--file", str(complete), "--path", "/tmp/ctrlshare")
    check(result.returncode == 1 and conflict.returncode == 1, "invalid argument status")

    result = cli("--file", str(complete), "--slot", "right", "--json", "--raw")
    payload = json.loads(result.stdout) if result.stdout else {}
    slots = payload.get("slots", [])
    check(result.returncode == 0 and len(slots) == 1 and
          slots[0].get("slot") == "right" and len(slots[0].get("raw_hex", "")) == 1024,
          "slot and raw json", result.stderr)

    result = cli("--file", str(complete), "--json", "--probe")
    check(result.returncode == 1, "static probe rejection", result.stderr)

    proc = subprocess.Popen([str(diag), "--file", str(complete), "--json", "--observe"],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    ready, _, _ = select.select([proc.stdout], [], [], 2.0)
    line = proc.stdout.readline() if ready else ""
    proc.terminate()
    try:
        proc.communicate(timeout=2)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.communicate()
    try:
        observed = json.loads(line)
    except json.JSONDecodeError:
        observed = {}
    check(observed.get("schema") == "pn2-ctrl-diag/1" and observed.get("sequence") == 0,
          "observe stream json", line)

    print(f"{checks - failures}/{checks} checks passed")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
