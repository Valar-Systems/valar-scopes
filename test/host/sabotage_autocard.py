"""The auto card's sabotages (#427: include/AutoCard.h and its wiring in src/AircraftManager.cpp). Each plants ONE break
into a copy and requires the named checks to turn red, no fewer and no more. The tree itself is never touched. X1 (the
switch's default) is graded by test_autocard_settings.cpp and is not planted here.

    python -I sabotage_autocard.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig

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

if not (sc.wants_anchors() or sc.wants_control()) and sys.argv[1:]:
    ROOT, CXX = sys.argv[1:]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]

HEADER = os.path.join("include", "AutoCard.h")
AGE = os.path.join("include", "PictureAge.h")   # the test asks the age rule itself (AG4)
SOURCE = os.path.join("src", "AircraftManager.cpp")
TEST = os.path.join("test", "host", "test_autocard.cpp")
CHECK = os.path.join("test", "host", "check_autocard_open.py")
TEST_COUNT = 36

GAP = "    if (g.haveLastCard && Since(g.nowMs, g.lastCardEndMs) < (int32_t)GAP_MS) return -1;\n"
TOUCHED = "    if (o.touched) return false;\n"
SKIPS = "        if (c[i].onGround || c[i].firedThisPass || c[i].tooOld) continue;\n"
OPENS = "    tracked.autoCardFired = true;   // once per pass\n"
SPARES = "    if (inDetail && !(autoCardOpen && !autoCard.touched) &&\n"
ASKS = "                     !PictureFreshForAlert(kv.second)};"
LINE = "    if (g.staleLine) return -1;\n"
CLOUD = "    if (!g.cloudSource) return -1;\n"
ASKS_LINE = "    g.staleLine = StaleLineShows();     // ... nor while the STALE line shows\n"
ASKS_CLOUD = "    g.cloudSource = useCloudSource; "
SHOWS = "    return NeedsReverify() || CurrentStaleStage() != StaleStage::Live;\n"
PAINTS = "    if (!StaleLineShows())\n        return false;\n"

# (label, file, old, new, the checks that must go red: test ids for the header, S ids for the source)
PLANTS = [
    ("X2 the gap is ignored", HEADER, GAP, "", {"A11"}),
    ("X3 a touched card is closed", HEADER, TOUCHED, "", {"C4"}),
    ("X4 the open counts as a card open", SOURCE, OPENS, OPENS + "    usageStore.CardOpened();\n", {"S1"}),
    ("X6 the idle close shuts an auto card", SOURCE, SPARES, "    if (inDetail &&\n", {"S3"}),
    ("X-OLD1 a too-old contact is not skipped", HEADER, SKIPS,
     "        if (c[i].onGround || c[i].firedThisPass) continue;\n", {"AG1", "AG2", "AG4"}),
    ("X-OLD2 the card does not ask the age rule", SOURCE, ASKS, "                     false};", {"S4"}),
    ("X-OLD3 only too-old contacts qualify", HEADER, SKIPS,
     "        if (c[i].onGround || c[i].firedThisPass || !c[i].tooOld) continue;\n",
     {"A1", "A2", "A3", "A7", "A11", "A12", "A13", "AG1", "AG2", "AG3", "AG4", "AL2", "AS2"}),
    ("X-LINE1 the rule ignores the STALE line", HEADER, LINE, "", {"AL1"}),
    ("X-LINE2 the card does not ask about the line", SOURCE, ASKS_LINE, "", {"S5"}),
    ("X-LINE3 NEEDS VERIFY is not the line", SOURCE, SHOWS,
     "    return CurrentStaleStage() != StaleStage::Live;\n", {"S6"}),
    ("X-LINE4 the banner decides for itself again", SOURCE, PAINTS,
     "    if (!NeedsReverify() && CurrentStaleStage() == StaleStage::Live)\n        return false;\n", {"S6"}),
    ("X-SRC1 the rule ignores the source", HEADER, CLOUD, "", {"AS1"}),
    ("X-SRC2 every board counts as a cloud board", SOURCE, ASKS_CLOUD, "    g.cloudSource = true; ", {"S7"}),
]


def test_red(output):
    return {m.group(1) for m in re.finditer(r"^\s*FAIL\s+([A-Z]+\d+)\s", output, re.M)}


def check_red(output):
    red = set()
    m = re.search(r"^S1 .*forbidden calls found: (.*)$", output, re.M)
    if m and m.group(1).strip() != "none":
        red.add("S1")
    return red | {m.group(1) for m in re.finditer(r"^(S[3-7]) .*: False$", output, re.M)}


def build_and_run(root, tmp, tag):
    exe = os.path.join(tmp, f"t_{tag}.exe")
    c = subprocess.run([CXX, *FLAGS, os.path.join(root, TEST), "-o", exe], capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: the test did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    return subprocess.run([exe], capture_output=True, text=True)


def run_check(root):
    return subprocess.run([sys.executable, "-I", os.path.join(ROOT, CHECK), root], capture_output=True, text=True)


def main():
    tmp = tempfile.mkdtemp(prefix="ac-sab-")
    try:
        try:
            r0 = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if r0.returncode != 0 or f"{TEST_COUNT} checks, 0 failures" not in r0.stdout:
            print(f"  RIG: the unplanted test did not pass with {TEST_COUNT} checks\n{r0.stdout[-600:]}")
            return 2
        c0 = run_check(ROOT)
        if c0.returncode != 0:
            print(f"  RIG: the unplanted source check did not pass (exit {c0.returncode})\n{c0.stdout[-600:]}")
            return 2
        print(f"  control: test_autocard {TEST_COUNT} checks, 0 failures; check_autocard_open exit 0")
        bad = 0
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            if original.count(old) != 1:
                print(f"  RIG {label}: the anchor occurs {original.count(old)} times: {old!r}")
                return 2
            root = os.path.join(tmp, f"p{i}")
            os.makedirs(os.path.join(root, os.path.dirname(rel)))
            if rel == HEADER:
                os.makedirs(os.path.join(root, "test", "host"))
                shutil.copy(os.path.join(ROOT, TEST), os.path.join(root, TEST))
                shutil.copy(os.path.join(ROOT, AGE), os.path.join(root, AGE))
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(original.replace(old, new))
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            if rel == HEADER:
                try:
                    r = build_and_run(root, tmp, f"p{i}")
                except sc.Rig:
                    return 2
                got = test_red(r.stdout)
            else:
                r = run_check(root)
                if r.returncode >= 2:
                    print(f"  RIG {label}: the source check could not read the planted copy (exit {r.returncode})")
                    return 2
                got = check_red(r.stdout)
            ok = r.returncode == 1 and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)}), exit {r.returncode}")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("AUTO CARD SABOTAGES AS PREDICTED" if bad == 0 else f"AUTO CARD SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {"test_autocard": ("checks", TEST_COUNT), "check_autocard_open.py": ("exit", 0)}


def control():
    with tempfile.TemporaryDirectory() as td:
        exe = os.path.join(td, "test_autocard.exe")
        subprocess.run([CXX, *FLAGS, os.path.join(ROOT, TEST), "-o", exe], capture_output=True, text=True)
        subprocess.run([exe], capture_output=True, text=True)
        subprocess.run([sys.executable, "-I", os.path.join(ROOT, CHECK), ROOT], capture_output=True, text=True)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())
