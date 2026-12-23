"""The highlight colors' sabotages (registration REG_HIGHLIGHT, H5). Each plants ONE change into a copy of
include/HighlightColors.h or test/host/test_highlight_colors.cpp and requires the test to turn red in exactly the checks
named. The tree is never touched: the two files' sha256 are read before and after, and a change is the RIG.

  KS1  TABLE[0] made the rule's red C2, not his teal C8         -> X6 X8
  KS2  TABLE[0] made watchlist amber 255,140,0 (a taken color) -> X1 X6 X7 X8
  KS3  D = 1 in the test (the control can no longer fail)       -> X0
       (registered: {X0} because the rule still takes one each from red, blue, teal and gold, and teal is still C8)
  (REG_HIGHLIGHT 2026-12-22T20:20:05Z, teal only: the table holds one color, his pick on the glass.)

KS1 and KS2 are color plants, so each goes through sabotage_common.prove_colour: a plant whose colors share an RGB565
value would plant nothing the panel can see, and is refused.

    python -I sabotage_highlight_colors.py [<repo-root> <c++ compiler>]   exit 0 as predicted, 1 otherwise, 2 the rig
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes, Rigs, prove_colour

if not (sc.wants_anchors() or sc.wants_control()) and sys.argv[1:]:
    ROOT, CXX = sys.argv[1:]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]

HEADER = os.path.join("include", "HighlightColors.h")
TEST = os.path.join("test", "host", "test_highlight_colors.cpp")
SOURCES = (HEADER, TEST)
TEST_COUNT = 6

ROW0 = "    {40, 200, 140},  // C8, teal: his pick on the glass (22 Dec)\n"

# (label, file, old, new, is a color plant, the checks that must go red)
PLANTS = [
    ("KS1 TABLE[0] the rule's red C2", HEADER, ROW0,
     "    {230, 30, 110},  // C8, teal: his pick on the glass (22 Dec)\n", True, {"X6", "X8"}),
    ("KS2 TABLE[0] watchlist amber, a taken color", HEADER, ROW0,
     "    {255, 140, 0},  // C8, teal: his pick on the glass (22 Dec)\n", True, {"X1", "X6", "X7", "X8"}),
    ("KS3 D = 1: the control cannot fail", TEST, "static const double D = 25.0;\n",
     "static const double D = 1.0;\n", False, {"X0"}),
]


def test_red(output):
    return {m.group(1) for m in re.finditer(r"^\s*FAIL\s+(\w+)\s", output, re.M)}


def build_and_run(src_root, tmp, tag):
    exe = os.path.join(tmp, f"t_{tag}.exe")
    c = subprocess.run([CXX, *FLAGS, "-I" + os.path.join(src_root, "include"), os.path.join(src_root, TEST), "-o", exe],
                       capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: the test did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    return subprocess.run([exe], capture_output=True, text=True)


def shas():
    return {rel: hashlib.sha256(open(os.path.join(ROOT, rel), "rb").read()).hexdigest() for rel in SOURCES}


def plant(i, label, rel, old, new, colour, want, tmp):
    original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
    if original.count(old) != 1:
        print(f"  RIG {label}: the anchor occurs {original.count(old)} times: {old.strip()[:70]!r}")
        raise sc.Rig()
    if colour:
        try:
            sc.prove_colour(label, old, new)
        except sc.Refused as e:
            print(f"  REFUSED {e}")
            raise sc.Rig()
    root = os.path.join(tmp, f"k{i}")
    for other in SOURCES:
        os.makedirs(os.path.dirname(os.path.join(root, other)), exist_ok=True)
        shutil.copy(os.path.join(ROOT, other), os.path.join(root, other))
    target = os.path.join(root, rel)
    open(target, "w", encoding="utf-8", newline="").write(original.replace(old, new))
    if open(target, encoding="utf-8", newline="").read() == original:
        print(f"  RIG {label}: the plant did not apply")
        raise sc.Rig()
    r = build_and_run(root, tmp, f"k{i}")
    if r.returncode >= 2 or not sc.COUNT.search(r.stdout):
        print(f"  RIG {label}: the planted test did not run (exit {r.returncode})")
        raise sc.Rig()
    got = test_red(r.stdout)
    ok = r.returncode == 1 and got == want
    print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)}), exit {r.returncode}")
    return ok


def main():
    before = shas()
    rigs = sc.Rigs()
    tmp = tempfile.mkdtemp(prefix="hc-sab-")
    bad = 0
    try:
        try:
            r0 = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if r0.returncode != 0 or f"{TEST_COUNT} checks, 0 failures" not in r0.stdout:
            print(f"  RIG: the unplanted test did not pass with {TEST_COUNT} checks\n{r0.stdout[-600:]}")
            return 2
        print(f"  control: test_highlight_colors {TEST_COUNT} checks, 0 failures")
        for i, (label, rel, old, new, colour, want) in enumerate(PLANTS):
            ok = rigs.run(label, plant, i, label, rel, old, new, colour, want, tmp)
            if ok is False:
                bad += 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if shas() != before:
        print("  RIG: a tree file's bytes changed during the run")
        return 2
    print("  the tree's HighlightColors.h and test_highlight_colors.cpp: the same bytes after as before")
    print("HIGHLIGHT COLOR SABOTAGES AS PREDICTED" if bad == 0 and not rigs.names
          else f"HIGHLIGHT COLOR SABOTAGES: {bad} NOT AS PREDICTED")
    return rigs.close(0 if bad == 0 else 1)


def anchor_entries():
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _, _ in PLANTS]


CONTROL_TABLE = {"test_highlight_colors": ("checks", TEST_COUNT)}


def control():
    with tempfile.TemporaryDirectory() as td:
        try:
            build_and_run(ROOT, td, "control")
        except sc.Rig:
            pass


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())
