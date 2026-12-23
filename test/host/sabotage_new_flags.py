"""The gold NEW's sabotages (include/NewFlags.h). Each plants ONE break into a copy of include/NewFlags.h or
src/AircraftManager.cpp and requires the named check to turn red in exactly the cases named, no fewer and no more. The
tree itself is never touched. Every row's cases were worked out by hand from the rule before the first run.

    python -I sabotage_new_flags.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig

With no arguments the root is this file's own repo and the compiler is $CXX, as in sabotage_picture_age.py (run.sh's
--anchors and --control passes run every driver that way). An explicit pair is still honoured.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes

# run.sh's --anchors, --control and full passes give no arguments: the root is then this file's own repo.
if not (sc.wants_anchors() or sc.wants_control()) and sys.argv[1:]:
    ROOT, CXX = sys.argv[1:]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]

HEADER = os.path.join("include", "NewFlags.h")
SOURCE = os.path.join("src", "AircraftManager.cpp")
LIMIT = "constexpr int MAX_FLAGS = 3;"
NEARER = "    if (d2 != otherD2) return d2 < otherD2;"
REAL = "    if (!(d2 >= 0.0f)) return;"
QUALIFIES = "    return logbookOn && claimable && !onGround && inView();"
THE_FLAG = "            rc.claimFlag = newflags::Has(nearestNew, e.first.c_str());"
THE_RING = "            backbuffer.drawCircle(x, y, 7, lgfx::color888(255, 215, 0));\n        }\n"
THE_ASK = "            if (newflags::Qualifies(logbookEnabled, t.claimable, t.state.onGround, [&] {"
NEAR_ASKS = "            const float d2 = centreD2(t);"

# Where a scenario holds more than three that qualify, a wrong limit shows in it.
OVER_THREE = {"N1", "N2", "N5", "N6", "N7", "N8", "N9", "N10", "N12"}

# (label, file, [(old, new)], the cases that must go red: test ids for the header, W ids for the source)
PLANTS = [
    ("X1 no limit", HEADER, [(LIMIT, "constexpr int MAX_FLAGS = 64;")], OVER_THREE),
    # N9 stays green: at one distance the address still decides.
    ("X2 the farthest instead of the nearest", HEADER, [(NEARER, "    if (d2 != otherD2) return d2 > otherD2;")],
     OVER_THREE - {"N9"}),
    # Only the two cases that change the order can see it: the others are fed nearest first.
    ("X3 the first three met", HEADER, [(REAL, REAL + "\n    if (s.n == MAX_FLAGS) return;")], {"N2", "N9"}),
    ("X4 a limit of four", HEADER, [(LIMIT, "constexpr int MAX_FLAGS = 4;")], OVER_THREE),
    ("X5 ground traffic counts", HEADER, [(QUALIFIES, "    (void)onGround; return logbookOn && claimable && inView();")],
     {"N5"}),
    ("X6 claimed types count", HEADER, [(QUALIFIES, "    (void)claimable; return logbookOn && !onGround && inView();")],
     {"N4", "N6", "N7", "N10"}),
    ("X8 a distance that is not a number is accepted", HEADER, [(REAL, "")], {"N8"}),
    ("X9 the logbook switch is ignored", HEADER,
     [(QUALIFIES, "    (void)logbookOn; return claimable && !onGround && inView();")], {"N11"}),
    ("X10 the zoomed view is ignored", HEADER,
     [(QUALIFIES, "    (void)inView; return logbookOn && claimable && !onGround;")], {"N12"}),
    ("X7 the ring is drawn for every unclaimed type", SOURCE,
     [(THE_RING, "        }\n        if (logbookEnabled && tracked.claimable)\n"
                 "            backbuffer.drawCircle(x, y, 7, lgfx::color888(255, 215, 0));\n")], {"W1"}),
    ("X11 the flag is for every unclaimed type", SOURCE,
     [(THE_FLAG, "            rc.claimFlag = logbookEnabled && tracked.claimable;")], {"W1"}),
    ("X12 the pass never says on the ground", SOURCE, [(THE_ASK, THE_ASK.replace("t.state.onGround", "false"))], {"W2"}),
    ("X13 NEAR measures its own distance", SOURCE,
     [(NEAR_ASKS, "            auto [la, lo] = t.GetDisplayPosition();\n"
                  "            const float dLat = la - (float)lat, dLon = lo - (float)lon, d2 = dLat * dLat + dLon * dLon;")],
     {"W3"}),
]

TEST = os.path.join("test", "host", "test_new_flags.cpp")
WIRED = os.path.join("test", "host", "check_new_flags_wired.py")
TEST_COUNT = 12


def test_red(output):
    return {m.group(1) for m in re.finditer(r"^\s*FAIL\s+(N\d+)\s", output, re.M)}


def wired_red(output):
    return {m.group(1) for m in re.finditer(r"^(W\d) .*: False$", output, re.M)}


def build_and_run(root, tmp, tag):
    exe = os.path.join(tmp, f"t_{tag}.exe")
    c = subprocess.run([CXX, *FLAGS, os.path.join(root, TEST), "-o", exe], capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: the test did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    return subprocess.run([exe], capture_output=True, text=True)


def run_wired(root):
    return subprocess.run([sys.executable, "-I", os.path.join(ROOT, WIRED), root], capture_output=True, text=True)


def main():
    tmp = tempfile.mkdtemp(prefix="nf-sab-")
    try:
        try:
            r0 = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if r0.returncode != 0 or f"{TEST_COUNT} checks, 0 failures" not in r0.stdout:
            print(f"  RIG: the unplanted test did not pass with {TEST_COUNT} checks\n{r0.stdout[-600:]}")
            return 2
        w0 = run_wired(ROOT)
        if w0.returncode != 0:
            print(f"  RIG: the unplanted wiring check did not pass (exit {w0.returncode})\n{w0.stdout[-600:]}")
            return 2
        print(f"  control: test_new_flags {TEST_COUNT} checks, 0 failures; check_new_flags_wired exit 0")
        bad = 0
        for i, (label, rel, edits, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            planted = original
            for old, new in edits:
                if planted.count(old) != 1:
                    print(f"  RIG {label}: the anchor occurs {planted.count(old)} times: {old!r}")
                    return 2
                planted = planted.replace(old, new)
            root = os.path.join(tmp, f"p{i}")
            os.makedirs(os.path.join(root, os.path.dirname(rel)))
            if rel == HEADER:
                os.makedirs(os.path.join(root, "test", "host"))
                shutil.copy(os.path.join(ROOT, TEST), os.path.join(root, TEST))
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(planted)
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            if rel == HEADER:
                try:
                    r = build_and_run(root, tmp, f"p{i}")
                except sc.Rig:
                    return 2
                got = test_red(r.stdout)
            else:
                r = run_wired(root)
                if r.returncode >= 2:
                    print(f"  RIG {label}: the wiring check could not read the planted copy (exit {r.returncode})")
                    return 2
                got = wired_red(r.stdout)
            ok = r.returncode == 1 and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)}), exit {r.returncode}")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("NEW FLAG SABOTAGES AS PREDICTED" if bad == 0 else f"NEW FLAG SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, edits, _ in PLANTS for old, _ in edits]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {"test_new_flags": ("checks", TEST_COUNT), "check_new_flags_wired.py": ("exit", 0)}


def control():
    with tempfile.TemporaryDirectory() as td:
        exe = os.path.join(td, "test_new_flags.exe")
        subprocess.run([CXX, *FLAGS, os.path.join(ROOT, TEST), "-o", exe], capture_output=True, text=True)
        subprocess.run([exe], capture_output=True, text=True)
        subprocess.run([sys.executable, "-I", os.path.join(ROOT, WIRED), ROOT], capture_output=True, text=True)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())
