"""The dimming's night: its sabotages (include/DimNight.h; docs/no-location-dim.md). Each plants ONE break into a copy of
include/DimNight.h or src/AircraftManager.cpp and requires the checks to turn red in exactly the rows named, no fewer and
no more. The tree itself is never touched. Every plant's rows were written down before the code.

    python -I sabotage_dim_night.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig

With no arguments the root is this file's own repo and the compiler is $CXX (run.sh's --anchors and --control passes run
every driver that way).
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes

if not (sc.wants_anchors() or sc.wants_control()) and sys.argv[1:]:
    ROOT, CXX = sys.argv[1:]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]

HEADER = os.path.join("include", "DimNight.h")
SOURCE = os.path.join("src", "AircraftManager.cpp")
RULE = "    return clockSet && haveLocation && sunIsDown();"
DIM = "dimnight::IsNight(synced, hasLocation, [&] { return isNightNow(lat, lon, utc); })"
CARD = "dimnight::IsNight(g.clockSynced, hasLocation, [&] { return isNightNow(lat, lon, utc); })"

# (label, file, old, new, the rows that must go red: N rows for the header, D rows for the source)
PLANTS = [
    ("S1 the rule ignores the location", HEADER, RULE,
     "    (void)haveLocation;\n    return clockSet && sunIsDown();", {"N1"}),
    ("S2 the rule ignores the clock", HEADER, RULE,
     "    (void)clockSet;\n    return haveLocation && sunIsDown();", {"N2"}),
    ("S3 the rule never says night", HEADER, RULE,
     "    return clockSet && haveLocation && sunIsDown() && false;", {"N3", "N5"}),
    ("S4 the dim asks the sun directly again", SOURCE, DIM, "synced && isNightNow(lat, lon, utc)", {"D1"}),
    ("S5 the auto card asks the sun directly again", SOURCE, CARD, "g.clockSynced && isNightNow(lat, lon, utc)", {"D2"}),
    ("S6 the dim passes true for the location", SOURCE, DIM, DIM.replace("hasLocation", "true"), {"D1"}),
]

# The suite count lives here and nowhere else (lint_driver_counts.py): the run path and --control both read it.
NIGHT_CHECKS = 6
TEST = "test_dim_night"
WIRED = os.path.join("test", "host", "check_dim_night_wired.py")


def red(output):
    return ({m.group(1) for m in re.finditer(r"^\s*FAIL\s+(N\d)\s", output, re.M)}
            | {m.group(1) for m in re.finditer(r"^(D\d) .*: False$", output, re.M)})


def build_and_run(root, tmp, tag):
    exe = os.path.join(tmp, f"{TEST}_{tag}.exe")
    c = subprocess.run([CXX, *FLAGS, os.path.join(root, "test", "host", TEST + ".cpp"), "-o", exe],
                       capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: {TEST} did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    r = subprocess.run([exe], capture_output=True, text=True)
    return r.stdout, r.returncode


def run_wired(root):
    r = subprocess.run([sys.executable, "-I", os.path.join(ROOT, WIRED), root], capture_output=True, text=True)
    return r.stdout, r.returncode


def main():
    tmp = tempfile.mkdtemp(prefix="dn-sab-")
    try:
        try:
            out, code = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if code != 0 or f"{NIGHT_CHECKS} checks, 0 failures" not in out:
            print(f"  RIG: the unplanted test did not pass with {NIGHT_CHECKS} checks\n{out[-600:]}")
            return 2
        out, code = run_wired(ROOT)
        if code != 0:
            print(f"  RIG: the unplanted wiring check did not pass (exit {code})\n{out[-600:]}")
            return 2
        print(f"  control: {TEST} {NIGHT_CHECKS} checks, 0 failures; check_dim_night_wired exit 0")
        bad = 0
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            if original.count(old) != 1:
                print(f"  RIG {label}: the anchor occurs {original.count(old)} times: {old!r}")
                return 2
            root = os.path.join(tmp, f"p{i}")
            os.makedirs(os.path.join(root, os.path.dirname(rel)))
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(original.replace(old, new))
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            if rel == HEADER:
                shutil.copy(os.path.join(ROOT, "include", "SolarDim.h"), os.path.join(root, "include"))
                os.makedirs(os.path.join(root, "test", "host"))
                shutil.copy(os.path.join(ROOT, "test", "host", TEST + ".cpp"), os.path.join(root, "test", "host"))
                try:
                    out, code = build_and_run(root, tmp, f"p{i}")
                except sc.Rig:
                    return 2
            else:
                out, code = run_wired(root)
            if code not in (0, 1):
                print(f"  RIG {label}: a check did not run (exit {code})")
                return 2
            got = red(out)
            ok = code == 1 and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)})")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("DIM NIGHT SABOTAGES AS PREDICTED" if bad == 0 else f"DIM NIGHT SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {TEST: ("checks", NIGHT_CHECKS), "check_dim_night_wired.py": ("exit", 0)}


def control():
    with tempfile.TemporaryDirectory() as td:
        build_and_run(ROOT, td, "control")
        run_wired(ROOT)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())
